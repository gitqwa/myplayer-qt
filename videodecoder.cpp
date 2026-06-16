#include "audiodecoder.h"
#include "videodecoder.h"
#include <QDebug>

VideoDecoder::VideoDecoder(QObject *parent)
    :QThread(parent)
{
    avformat_network_init();
}

VideoDecoder::~VideoDecoder()
{
    close();
}

bool VideoDecoder::openFile(const QString &fileName)
{
    mFormatCtx = avformat_alloc_context();
    if(avformat_open_input(&mFormatCtx, fileName.toUtf8().constData(), nullptr, nullptr) < 0)
    {
        qDebug() << "fail to open file: " << fileName;
        cleanup();
        return false;
    }
    if(avformat_find_stream_info(mFormatCtx, nullptr) < 0)
    {
        qDebug() << "fail to get stream info: " << fileName;
        cleanup();
        return false;
    }
    mVideoStreamIndex = -1;
    for(unsigned int i = 0; i < mFormatCtx->nb_streams; i++)
    {
        if(mFormatCtx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO)
        {
            mVideoStreamIndex = i;
            break;
        }
    }
    if(mVideoStreamIndex == -1)
    {
        qDebug() << "fail to get video " << fileName;
        cleanup();
        return false;
    }
    AVStream *videoStream = mFormatCtx->streams[mVideoStreamIndex];
    mTimeBase = videoStream->time_base;
    double frameRate = 25.0;
    if(videoStream->avg_frame_rate.den && videoStream->avg_frame_rate.num)
        frameRate = av_q2d(videoStream->avg_frame_rate);

    int64_t duration = 0;
    if(mFormatCtx->duration != AV_NOPTS_VALUE)
    {
        duration = mFormatCtx->duration * 1000/ AV_TIME_BASE;
    }
    else if(videoStream->duration != AV_NOPTS_VALUE)
    {
        duration = videoStream->duration * av_q2d(mTimeBase)*1000;
    }
    if(!initVideo())
        return false;
    qDebug() << "finish open file";
    return true;
}

bool VideoDecoder::initVideo()
{
    AVStream *videoStream = mFormatCtx->streams[mVideoStreamIndex];
    AVCodecParameters *codecPar = videoStream->codecpar;

    const AVCodec *codec = avcodec_find_decoder(codecPar->codec_id);
    if(!codec)
    {
        qDebug() << "unsupported codec";
        return false;
    }
    mVideoCodecCtx = avcodec_alloc_context3(codec);
    if(!mVideoCodecCtx)
    {
        qDebug() << "fail to allocate codec context";
        return false;
    }
    if(avcodec_parameters_to_context(mVideoCodecCtx, codecPar) < 0)
    {
        qDebug() << "fail to copy codec params";
        return false;
    }

    if(avcodec_open2(mVideoCodecCtx, codec, nullptr) < 0)
    {
        qDebug() << "fail to open codec";
        return false;
    }
    qDebug() << "finish init video";
    return true;
}

void VideoDecoder::run()
{
    AVPacket *packet = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    mStartTime = av_gettime();
    while(mIsRunning)
    {
        {
            QMutexLocker lock(&mStateMutex);
            if(mCurrentState == PausedState)
            {
                av_usleep(100000);
                continue;
            }
            if(mCurrentState == StoppedState)
            {
                break;
            }
        }
        {
            QMutexLocker lock(&mSeekMutex);
            if(mIsSeeking)
            {
                int64_t targetPos = av_rescale_q(mSeekPos, AV_TIME_BASE_Q, mFormatCtx->streams[mVideoStreamIndex]->time_base);
                int ret = av_seek_frame(mFormatCtx, mVideoStreamIndex, targetPos, AVSEEK_FLAG_BACKWARD);
                avcodec_flush_buffers(mVideoCodecCtx);
                // Bug12修复：seek 后重置时间基准
                // 同时丢弃当前 packet（其 pts 属于旧位置，不应继续送解码器）
                if(packet) av_packet_unref(packet);
                {
                    QMutexLocker stateLock(&mStateMutex);
                    mStartTime = av_gettime() - mSeekPos;
                }
                mIsSeeking = false;
                // Bug12/Bug15修复：seek 之后凡是 pts < mSeekPos 的帧都丢
                // 原因1：av_seek_frame(BACKWARD) 跳到最近关键帧，关键帧 pts 一定 <= 目标；
                //        flush + 重排序后，前几帧的 pts 都可能 < mSeekPos，仅丢 1 帧不够
                // 原因2（多次快速 seek 场景）：audio 线程 seek 跑得比 video 线程快，
                //        video 还在显示 seek 前的旧帧时 audioClock 已更新到新位置，
                //        diff 会瞬间算成 +10s+ 并触发 av_usleep(diff-40000) 直接卡死几秒
                // 修法：直接把 mNeedDropFramesUntilUs 设为 mSeekPos，video 持续丢帧直到
                //        framePtsUs >= mSeekPos 才送显，天然避开"用旧帧算 diff"的问题
                mNeedDropFramesUntilUs = mSeekPos;
                qDebug() << "seek video to" << mSeekPos << "ret=" << ret;
            }
        }
        int ret = av_read_frame(mFormatCtx, packet);
        if(ret < 0)
        {
            if(ret == AVERROR_EOF)
            {
                // Bug8修复：循环播放时重置时间基准，避免第二遍快进
                av_seek_frame(mFormatCtx, mVideoStreamIndex, 0, AVSEEK_FLAG_BACKWARD);
                if(mVideoCodecCtx)
                    avcodec_flush_buffers(mVideoCodecCtx);
                mStartTime = av_gettime();
                continue;
            }
            break;
        }
        if(packet->stream_index == mVideoStreamIndex)
        {
            ret = avcodec_send_packet(mVideoCodecCtx, packet);
            if(ret < 0)
            {
                av_packet_unref(packet);
                continue;
            }
            // 一个 packet 可能解出多帧，循环收取所有帧
            while(true)
            {
                ret = avcodec_receive_frame(mVideoCodecCtx, frame);
                if(ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
                    break;  // 需要更多数据或已结束，退出等待下一个 packet
                if(ret < 0)
                {
                    qDebug() << "error decoding frame, ret=" << ret;
                    break;
                }

                PlayerState currentState;
                {
                    QMutexLocker locker(&mStateMutex);
                    currentState = mCurrentState;
                }
                if(currentState == PlayingState)
                {
                    // Bug12/Bug15修复：seek 后持续丢弃 pts < mSeekPos 的帧（不只丢 1 帧）
                    // 关键点：必须在算 diff 之前判断！否则旧帧 + 新 audioClock 会算出
                    // 巨大的正 diff，触发 av_usleep(几秒) 让视频卡住
                    int64_t framePtsUsForCheck = 0;
                    bool frameHasPts = (frame->pts != AV_NOPTS_VALUE);
                    if(frameHasPts)
                    {
                        framePtsUsForCheck = frame->pts * av_q2d(mTimeBase) * 1000000;
                    }
                    if(mNeedDropFramesUntilUs >= 0 && frameHasPts &&
                       framePtsUsForCheck < mNeedDropFramesUntilUs)
                    {
                        // 旧帧或 seek 目标位置之前的帧，直接丢弃
                        av_frame_unref(frame);
                        continue;
                    }
                    // 收到一帧 pts >= mSeekPos 的新帧，关闭"持续丢弃"开关
                    if(mNeedDropFramesUntilUs >= 0)
                    {
                        mNeedDropFramesUntilUs = -1;
                    }

                    // ret == 0：成功收到一帧，立即处理
                    QImage image = convertFrameToQImage(frame);
                    if(!image.isNull())
                    {
                        int64_t pts = frame->pts;
                        if(pts != AV_NOPTS_VALUE)
                        {
                            int64_t videoPtsUs = pts * av_q2d(mTimeBase) * 1000000;

                            if(mAudioDecoder)
                            {
                                // Bug10修复：以音频为主时钟做音视频同步
                                int64_t audioClockUs = mAudioDecoder->getAudioClock();
                                int64_t diff = videoPtsUs - audioClockUs;
                                // Bug12修复：debug 打印（带时间戳便于排查多次 seek 场景）
//                                qDebug() << "[sync] videoPtsUs=" << videoPtsUs/1000
//                                         << "ms audioClockUs=" << audioClockUs/1000
//                                         << "ms diff=" << diff/1000 << "ms";
                                // Bug15修复：给 video 同步的 sleep 加硬上限
                                // 即使算出来 diff=+10s+，也最多 sleep 200ms 然后放行
                                // 原因：多次快速 seek 时 video/audio 线程时序不一致，
                                //        旧帧 + 新 audioClock 会瞬间算出巨大正 diff；
                                //        不设上限就会 av_usleep(几秒) 直接卡死视频
                                // （丢帧逻辑已经能拦住"pts < mSeekPos"的旧帧，
                                //   这里再设 sleep 上限是双重保险，拦住"算 diff 时钟轻微
                                //   不一致"的次要情况）
                                if(diff > 40000)  // 超前超过 40ms
                                {
                                    int64_t sleepUs = diff - 40000;
                                    if(sleepUs > 200000) sleepUs = 200000;  // 硬上限 200ms
                                    av_usleep(sleepUs);
                                }
                                // 视频滞后于音频超过 100ms：丢弃该帧
                                else if(diff < -100000)
                                {
                                    av_frame_unref(frame);
                                    continue;
                                }
                                // diff 在 [-100ms, 40ms] 范围内，正常显示
                            }
                            else
                            {
                                // 没有音频时，回退到系统时间同步
                                int64_t now = av_gettime();
                                int64_t timestamp = mStartTime + videoPtsUs;
                                int64_t delay = timestamp - now;
                                // 只睡眠合理范围内的延时（0~500ms），防止pts偏移导致卡死
                                if(delay > 0 && delay < 500000)
                                    av_usleep(delay);
                            }
                        }
                        emit frameReady(image);
                    }
                }
                av_frame_unref(frame);  // 释放当前帧，准备接收下一帧
            }
        }
        av_packet_unref(packet);
    }
    av_frame_free(&frame);
    av_packet_free(&packet);
}

QImage VideoDecoder::convertFrameToQImage(AVFrame *frame)
{
    if(!frame || !frame->data[0])
        return QImage();
    if(!mSwsCtx)
    {
        mSwsCtx = sws_getContext(frame->width, frame->height,
                                 (AVPixelFormat)frame->format,
                                 frame->width, frame->height,
                                 AV_PIX_FMT_RGB32,
                                 SWS_BILINEAR,
                                 nullptr, nullptr, nullptr);
    }
    if(!mSwsCtx)
        return QImage();

    QImage image(frame->width, frame->height, QImage::Format_ARGB32);

    uint8_t *destData[1] = {image.bits()};
    int destLineSize[1] = {(int)image.bytesPerLine()};
    sws_scale(mSwsCtx, frame->data, frame->linesize, 0, frame->height,
              destData, destLineSize);
    return image;
}

void VideoDecoder::close()
{
    mIsRunning = false;
    wait();
    cleanup();
}

void VideoDecoder::seek(const int64_t pos)
{
    QMutexLocker lock(&mSeekMutex);
    mIsSeeking = true;
    mSeekPos = pos;
}

void VideoDecoder::play()
{
    QMutexLocker locker(&mStateMutex);
    switch(mCurrentState)
    {
        case StoppedState:
        {
            if(!mIsRunning && mFormatCtx)
            {
                qDebug() << "play from stop";
                setState(PlayingState);
                mIsRunning = true;

                //跳转到开始,否则停止再开始会产生快进现象
                if(mFormatCtx && mVideoStreamIndex >= 0)
                {
                    av_seek_frame(mFormatCtx, mVideoStreamIndex, 0, AVSEEK_FLAG_BACKWARD);
                    if(mVideoCodecCtx)
                        avcodec_flush_buffers(mVideoCodecCtx);
                }
                mStartTime = av_gettime();
                start();   // 启动解码线程
            }
            break;
        }
        case PausedState:
        {
            qDebug() << "play from paused";
            if(mPauseTime > 0)
            {
                int64_t now = av_gettime();
                mStartTime += now - mPauseTime;
                mPauseTime = 0;
            }
            setState(PlayingState);
            break;
        }
        case PlayingState:
        {
            qDebug() << "play already";
            break;
        }
    }
}

void VideoDecoder::pause()
{
    QMutexLocker locker(&mStateMutex);
    if(mCurrentState == PlayingState)
    {
        qDebug() << "pause from playing";
        mPauseTime = av_gettime();
        setState(PausedState);
    }
}

void VideoDecoder::stop()
{
    {
        QMutexLocker lock(&mStateMutex);
        if(mCurrentState == StoppedState)
            return;
        setState(StoppedState);
    }
    mIsRunning = false;
    wait();
    mPauseTime = 0;
}

void VideoDecoder::setState(PlayerState state)
{
     if(mCurrentState != state)
        mCurrentState = state;
}

VideoDecoder::PlayerState VideoDecoder::getState()
{
    return mCurrentState;
}

void VideoDecoder::cleanup()
{
    if(mSwsCtx)
    {
        sws_freeContext(mSwsCtx);
        mSwsCtx = nullptr;
    }
    if(mVideoCodecCtx)
    {
        avcodec_free_context(&mVideoCodecCtx);
    }
    if(mFormatCtx)
    {
        avformat_close_input(&mFormatCtx);
        mFormatCtx = nullptr;
    }
    mVideoStreamIndex = -1;
}

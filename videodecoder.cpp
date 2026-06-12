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
                av_seek_frame(mFormatCtx, mVideoStreamIndex, targetPos, AVSEEK_FLAG_BACKWARD);
                avcodec_flush_buffers(mVideoCodecCtx);
                // Bug11修复：seek 后重置 mStartTime（无音频时的兜底同步用）
                // 虽然有音频主时钟，但 mStartTime 在 else 分支仍被使用，也需同步重置
                mStartTime = av_gettime() - mSeekPos;
                mIsSeeking = false;
                qDebug() << "seek video to " << mSeekPos;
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

                                // 视频超前于音频：sleep 等待音频赶上
                                if(diff > 40000)  // 超前超过 40ms
                                {
                                    av_usleep(diff - 40000);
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

#include "audiodecoder.h"
#include <QDebug>

extern "C" {
#include <libavutil/time.h>
#include <libavutil/opt.h>
#include <libavutil/channel_layout.h>
}

AudioDecoder::AudioDecoder(QObject *parent)
    : QThread{parent}
{

}

AudioDecoder::~AudioDecoder()
{
    close();
}

bool AudioDecoder::openFile(const QString &filename)
{
    close();
    mFileName = filename;

    mFormatCtx = avformat_alloc_context();
    if(!mFormatCtx)
    {
        qDebug() <<"cannot allocate audio format context";
        return false;
    }
    if(avformat_open_input(&mFormatCtx, filename.toUtf8().constData(), nullptr, nullptr) < 0)
    {
        qDebug() << "open audio file fail " << filename;
        cleanup();
        return false;
    }
    if(avformat_find_stream_info(mFormatCtx, nullptr) < 0)
    {
        qDebug() << "cannot find audio streams: " << filename;
        cleanup();
        return false;
    }

    mAudioStreamIndex = -1;
    for(unsigned int index = 0; index < mFormatCtx->nb_streams; index++)
    {
        if(mFormatCtx->streams[index]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
        {
            mAudioStreamIndex = index;
            break;
        }
    }
    if(mAudioStreamIndex == -1)
    {
        qDebug() << "audio stream not exist";
        cleanup();
        return false;
    }
    if(!initAudio())
    {
        cleanup();
        return false;
    }
    mTotalDuraiton = av_rescale_q(mFormatCtx->streams[mAudioStreamIndex]->duration,
                                       mFormatCtx->streams[mAudioStreamIndex]->time_base,
                                       AV_TIME_BASE_Q);
    qDebug() << "finish open audio file";
    return true;
}

void AudioDecoder::close()
{
    stop();    // stop() 已包含 wait()，这里不再重复 wait
    cleanup();
}

void AudioDecoder::seek(const int64_t pos)
{
    QMutexLocker lock(&mSeekMutex);
    mIsSeeking = true;
    mSeekPos = pos;
}

void AudioDecoder::play()
{
    QMutexLocker lock(&mStateMutex);
    switch(mCurrentState)
    {
        case StoppedState:
        {
            mCurrentState = PlayingState;
            mIsRunning = true;
            qDebug() << "play: ====audio state: " << mCurrentState;
            start();
            break;
        }
        case PausedState:
        {
            mCurrentState = PlayingState;
            // Bug9修复：补偿暂停时长，调整音频时间基准
            // 否则 resume 后 targetTime 远小于当前时间，音频会加速追赶导致不同步
            int64_t now = av_gettime();
            mAudioBaseTime += (now - mPausedTime);
            qDebug() << "play: ====audio state: " << mCurrentState;
            break;
        }
        case PlayingState:
        {
            break;
        }
    }
}

void AudioDecoder::pause()
{
     QMutexLocker lock(&mStateMutex);
    if(mCurrentState == PlayingState)
    {
        mCurrentState = PausedState;
        mPausedTime = av_gettime();   // 记录暂停时刻，用于 resume 时补偿时间基准
    }
    qDebug() << "pause: ====audio state: " << mCurrentState;
}

void AudioDecoder::stop()
{
    {
        // 加锁只用来修改状态，修改完立刻释放锁
        QMutexLocker lock(&mStateMutex);
        if(mCurrentState == StoppedState)
            return;
        mIsRunning = false;
        mCurrentState = StoppedState;
    }
    // 锁释放后再 wait，run() 才能拿到锁正常退出
    wait();
}

void AudioDecoder::setState(PlayerState state)
{
    QMutexLocker lock(&mStateMutex);
    mCurrentState = state;
}

AudioDecoder::PlayerState AudioDecoder::getState()
{
    QMutexLocker lock(&mStateMutex);
    return mCurrentState;
}

int64_t AudioDecoder::getAudioClock()
{
    QMutexLocker lock(&mStateMutex);
    // 返回已发送音频的累计时长（微秒），作为音频主时钟
    // 注意：此值比声卡实际播放时间略超前（超前量 ≈ QAudioOutput 缓冲区大小），
    // 对同步精度要求不高的场景已足够
    return mAudioClock;
}

void AudioDecoder::run()
{
    AVPacket *packet = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    if(!packet || !frame)
    {
        qDebug() << "cannot alloc audio packet/frame";
        if(packet) av_packet_free(&packet);
        if(frame)  av_frame_free(&frame);
        return;
    }
    mStartTime = av_gettime();
    int64_t printTime = mStartTime;
    // Bug9修复：baseTime 和 audioClock 使用成员变量，
    // 使外部 play()/pause() 可以跨线程调整时间基准
    mAudioBaseTime = mStartTime;
    mAudioClock    = 0;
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
                int64_t targetPts = av_rescale_q(mSeekPos, AV_TIME_BASE_Q, mFormatCtx->streams[mAudioStreamIndex]->time_base);
                int seekRet = av_seek_frame(mFormatCtx, mAudioStreamIndex, targetPts, AVSEEK_FLAG_BACKWARD);
                avcodec_flush_buffers(mAudioCodecCtx);
                // Bug13修复：flush 之后，丢弃当前 packet（pts 属于旧位置）
                if(packet) av_packet_unref(packet);
                // Bug13修复：重置 swr 上下文，清掉残留缓存
                // 否则后续 swr_convert 会吐出旧位置的 PCM，且 mAudioClock 会被错误累加
                if(mSwrCtx)
                {
                    swr_close(mSwrCtx);
                    swr_init(mSwrCtx);
                }
                // Bug11修复：seek 后重置音频时钟到目标位置
                // mAudioClock 必须设为 seekPos，否则 VideoDecoder::getAudioClock()
                // 返回的还是旧的累计值，视频会误判为"自己大幅超前"并一直 sleep → 卡顿
                {
                    QMutexLocker stateLock(&mStateMutex);
                    mAudioBaseTime = av_gettime() - mSeekPos;
                    mAudioClock = mSeekPos;
                    // Bug12修复：seek 后用 frame->pts 重新校准 mAudioClock
                    // 原因：swr 重采样后输出样本数 ≠ frame->nb_samples（可能因 swr_get_delay 累积），
                    // 多次 seek 时 mAudioClock 的累加值会和实际播放时间偏差越来越大
                    mNeedCalibrateClock = true;
                    mFirstFramePtsUs = 0;
                }
                mIsSeeking = false;
                qDebug() << "seek audio to" << mSeekPos << "ret=" << seekRet;
            }
        }
        if(av_gettime() - printTime > 1000000)
        {
            printTime = av_gettime();
        }
        int ret = av_read_frame(mFormatCtx, packet);
        if(ret < 0)
        {
            if(ret == AVERROR_EOF)
            {
                av_seek_frame(mFormatCtx, mAudioStreamIndex, 0, AVSEEK_FLAG_BACKWARD);
                if(mAudioCodecCtx)
                    avcodec_flush_buffers(mAudioCodecCtx);
                // 循环播放时重置音频时钟和时间基准
                mAudioBaseTime = av_gettime();
                mAudioClock = 0;
                continue;
            }
            break;
        }
        // Bug1修复：只有音频流才送包+收帧，整个逻辑放在 if 内
        if(packet->stream_index == mAudioStreamIndex)
        {
            ret = avcodec_send_packet(mAudioCodecCtx, packet);
            if(ret < 0)
            {
                av_packet_unref(packet);
                continue;
            }

            while(true)
            {
                ret = avcodec_receive_frame(mAudioCodecCtx, frame);
                if(ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
                    break;
                if(ret < 0)
                {
                    qDebug() << "decode error";
                    break;
                }

            // Bug3修复：内层循环也检查暂停/停止状态
            {
                QMutexLocker lock(&mStateMutex);
                if(mCurrentState == PausedState || mCurrentState == StoppedState)
                {
                    av_frame_unref(frame);
                    break;
                }
            }

            // Bug13修复：seek 后的第一帧做特殊处理
            // 1) 丢弃 swr 缓存中可能存在的陈旧 PCM（重置后理论上不存在，但保险起见）
            // 2) 直接用 frame->pts 校准 mAudioClock，避免任何累加误差
            if(mNeedCalibrateClock)
            {
                if(frame->pts != AV_NOPTS_VALUE)
                {
                    int64_t framePtsUs = av_rescale_q(frame->pts,
                        mFormatCtx->streams[mAudioStreamIndex]->time_base,
                        AV_TIME_BASE_Q);
                    int64_t frameDurationUs = (frame->nb_samples * 1000000LL) / frame->sample_rate;
                    {
                        QMutexLocker stateLock(&mStateMutex);
                        // 校准：mAudioClock 设为 frame pts + 这帧时长的一半（取中点）
                        mAudioClock = framePtsUs + frameDurationUs / 2;
                        mAudioBaseTime = av_gettime() - mAudioClock;
                        mNeedCalibrateClock = false;
                    }
                    qDebug() << "[audio sync] calibrate clock:"
                             << "framePts=" << framePtsUs/1000
                             << "ms clock=" << mAudioClock/1000 << "ms";
                }
                else
                {
                    // frame 没有 pts，无法校准，跳过
                    av_frame_unref(frame);
                    continue;
                }
            }

            int64_t delay = swr_get_delay(mSwrCtx, frame->sample_rate);
            int64_t out_samples = av_rescale_rnd(delay + frame->nb_samples,
                                                 44100, frame->sample_rate, AV_ROUND_UP);

                // Bug2修复：buffer 大小用 AV_SAMPLE_FMT_S16（交错格式），与 swr 输出目标一致
                int out_buffer_size = av_samples_get_buffer_size(nullptr, 2,
                                                                 static_cast<int>(out_samples),
                                                                 AV_SAMPLE_FMT_S16, 1);
                if(out_buffer_size < 0)
                {
                    qDebug() << "get audio resample buffer failed";
                    av_frame_unref(frame);
                    continue;
                }

                QByteArray pcmData(out_buffer_size, 0);
                uint8_t *outputBuffer = reinterpret_cast<uint8_t*>(pcmData.data());

                // resample：S16 交错格式，输出单缓冲区
                int converted_samples = swr_convert(
                            mSwrCtx, &outputBuffer, static_cast<int>(out_samples),
                            (const uint8_t**)frame->data, frame->nb_samples);

                if(converted_samples > 0)
                {
                    // 2声道 * sizeof(int16_t) = 每帧实际字节数
                    int actual_size = converted_samples * 2 * static_cast<int>(sizeof(int16_t));
                    pcmData.resize(actual_size);

                    // Bug7修复：改用音频时钟做 pts 同步限速，替代固定的每帧 sleep 90%
                    // Bug14修复：不再用 converted_samples 推算 frameDurationUs
                    // 原因：swr 重采样后的 converted_samples 可能不等于 frame->nb_samples * (out_sr/in_sr)
                    // （swr 内部有缓存 + 重采样算法因素），导致 mAudioClock 累加偏离真实播放时间
                    // 改用 frame->pts 推算：mAudioClock 推进到"当前帧的中点"
                    int64_t frameDurationUs = 0;
                    int64_t frameMidPtsUs = 0;
                    if(frame->pts != AV_NOPTS_VALUE)
                    {
                        int64_t framePtsUs = av_rescale_q(frame->pts,
                            mFormatCtx->streams[mAudioStreamIndex]->time_base,
                            AV_TIME_BASE_Q);
                        frameDurationUs = (frame->nb_samples * 1000000LL) / frame->sample_rate;
                        frameMidPtsUs = framePtsUs + frameDurationUs / 2;
                    }
                    else
                    {
                        // 没有 pts 的兜底：使用 output 样本数（不精确但不会卡死）
                        frameDurationUs = (converted_samples * 1000000LL) / 44100;
                        frameMidPtsUs = mAudioClock + frameDurationUs / 2;
                    }

                    {
                        QMutexLocker stateLock(&mStateMutex);
                        // Bug14修复：用 frame->pts 推算 mAudioClock，不再累加
                        // 这样即使 swr 缓存/重采样有偏差，clock 始终基于真实 pts 推进
                        mAudioClock = frameMidPtsUs;
                    }

                    // 计算这帧应该在什么时间发送（baseTime + 已累计的音频时长）
                    int64_t targetTime = mAudioBaseTime + mAudioClock;
                    int64_t now = av_gettime();

                    // 如果解码跑在了播放时间前面，sleep 等待；如果跑慢了，不 sleep 直接追赶
                    if (targetTime > now)
                    {
                        int64_t sleepUs = targetTime - now;
                        // Windows 下 av_usleep 精度约 10~15ms，小于 3ms 的差值不 sleep，
                        // 靠 QAudioOutput 的缓冲区吸收微小 jitter
                        if (sleepUs > 3000)
                        {
                            av_usleep(sleepUs);
                        }
                    }

                    emit audioDataReady(pcmData);
                }
                av_frame_unref(frame);
            }
        }
        av_packet_unref(packet);
    }
    av_frame_free(&frame);
    av_packet_free(&packet);
}

bool AudioDecoder::initAudio()
{
    AVStream *audioStream = mFormatCtx->streams[mAudioStreamIndex];
    AVCodecParameters *codecParam = audioStream->codecpar;
    const AVCodec* codec = avcodec_find_decoder(codecParam->codec_id);
    if(codec == nullptr)
    {
        qDebug() << "cannot find audio codec";
        return false;
    }
    mAudioCodecCtx = avcodec_alloc_context3(codec);
    if(avcodec_parameters_to_context(mAudioCodecCtx, codecParam) < 0)
    {
        qDebug() << "fail to get audio codec context";
        return false;
    }
    if(avcodec_open2(mAudioCodecCtx, codec, nullptr) < 0)
    {
        qDebug() << "fail to open audio codec";
        return false;
    }
    //获取声道布局
    AVChannelLayout in_ch_layout;
    av_channel_layout_default(&in_ch_layout, mAudioCodecCtx->ch_layout.nb_channels);
    AVChannelLayout out_ch_layout = AV_CHANNEL_LAYOUT_STEREO;
    mSwrCtx = swr_alloc();
    if(!mSwrCtx)
    {
        qDebug() << "cannot alloc swrctx";
        return false;
    }
    int ret = swr_alloc_set_opts2(
                &mSwrCtx,
                &out_ch_layout,
                AV_SAMPLE_FMT_S16,
                44100,
                &mAudioCodecCtx->ch_layout,
                mAudioCodecCtx->sample_fmt,
                mAudioCodecCtx->sample_rate,
                0, nullptr);
    swr_init(mSwrCtx);
    qDebug() << "finish init audio";
    return true;
}

void AudioDecoder::cleanup()
{
    // 注意：cleanup 不再调用 stop()，由 close() 统一调用
    if(mSwrCtx)
    {
        swr_free(&mSwrCtx);
        mSwrCtx = nullptr;
    }
    if(mAudioCodecCtx)
    {
        avcodec_free_context(&mAudioCodecCtx);
    }
    if(mFormatCtx)
    {
        avformat_close_input(&mFormatCtx);
        mFormatCtx = nullptr;
    }
    mAudioStreamIndex = -1;
}

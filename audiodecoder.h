#ifndef AUDIODECODER_H
#define AUDIODECODER_H

#include <QObject>
#include <QThread>
#include <QMutex>
#include <QWaitCondition>
#include <QByteArray>
extern "C" {
#include <libavutil/time.h>
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswresample/swresample.h>
}

class AudioDecoder : public QThread
{
    Q_OBJECT
public:
    enum PlayerState
    {
        StoppedState,
        PlayingState,
        PausedState
    };
    explicit AudioDecoder(QObject *parent = nullptr);
    ~AudioDecoder();

    bool openFile(const QString &filename);
    void close();
    void seek(const int64_t pos);
    void play();
    void pause();
    void stop();
    void setState(PlayerState state);
    int64_t getDuration(){return mTotalDuraiton;}
    PlayerState getState();

    // Bug10：提供当前音频播放时钟（微秒），供 VideoDecoder 做音视频同步
    int64_t getAudioClock();

    // Bug13修复：重置 swr 上下文（seek 后清掉缓存，避免陈旧 PCM 数据影响 mAudioClock 累计）
    void resetSwrContext();

signals:
    void audioDataReady(const QByteArray &pcmData);
protected:
    void run() override;
private:
    bool initAudio();
    void cleanup();

 private:
    QString mFileName;
    PlayerState mCurrentState = StoppedState;

    AVFormatContext *mFormatCtx = nullptr;
    AVCodecContext *mAudioCodecCtx = nullptr;
    SwrContext *mSwrCtx = nullptr;
    int mAudioStreamIndex = -1;
    AVRational mAudioTimeBase;

    int64_t mStartTime = 0;
    int64_t mPausedTime = 0;

    // Bug9修复：baseTime 和 audioClock 提升为成员变量，
    // 使 pause/resume 时可以跨线程调整时间基准
    int64_t mAudioBaseTime = 0;    // 音频时间基准（微秒）
    int64_t mAudioClock    = 0;    // 已发送音频的累计时长（微秒）

    QMutex mStateMutex;
    bool   mIsRunning = false;
    int64_t mTotalDuraiton = 0;

    QMutex mSeekMutex;
    bool   mIsSeeking = false;
    int64_t mSeekPos = 0;//us

    // Bug12修复：seek 后丢弃首帧的音频累计时钟（与 frame->pts 推算的真实位置同步）
    int64_t mFirstFramePtsUs = 0;  // 重新解码后第一帧的 pts（用于校准 mAudioClock）
    bool    mNeedCalibrateClock = false;  // 重新解码后第一帧时用 frame->pts 校准 mAudioClock
};

#endif // AUDIODECODER_H

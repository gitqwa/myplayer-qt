#ifndef VIDEODECODER_H
#define VIDEODECODER_H

#include <QObject>
#include <QThread>
#include <QImage>
#include <QMutex>
#include <QWaitCondition>

extern "C" {
#include <libavutil/time.h>
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libavutil/imgutils.h>
}

// Bug10：前向声明，避免循环包含
class AudioDecoder;

class VideoDecoder : public QThread
{
    Q_OBJECT
public:
    enum PlayerState
    {
        StoppedState,
        PlayingState,
        PausedState
    };

    explicit VideoDecoder(QObject *parent = nullptr);
    ~VideoDecoder();

    bool openFile(const QString &fileName);
    void close();
    void seek(const int64_t pos);
    void play();
    void pause();
    void stop();
    void setState(PlayerState state);
    PlayerState getState();

    // Bug10：设置音频解码器指针，用于音视频同步
    void setAudioDecoder(AudioDecoder *decoder) { mAudioDecoder = decoder; }

signals:
    void frameReady(const QImage &image);

protected:
    void run() override;

private:
    bool initVideo();
    QImage convertFrameToQImage(AVFrame* frame);
    void cleanup();

private:
    QString mFileName;
    AVFormatContext *mFormatCtx = nullptr;
    int mVideoStreamIndex = -1;
    bool mIsRunning = false;
    PlayerState mCurrentState = StoppedState;
    AVCodecContext *mVideoCodecCtx = nullptr;
    SwsContext *mSwsCtx = nullptr;
    AVRational mTimeBase;
    QMutex mStateMutex;
    QWaitCondition mStateCondition;
    int64_t mStartTime = 0;
    int64_t mPauseTime = 0;
    int64_t mTotalPausedTime = 0;

    // Bug10：音频解码器指针，用于获取音频主时钟做同步
    AudioDecoder *mAudioDecoder = nullptr;

    QMutex  mSeekMutex;
    bool    mIsSeeking = false;
    int64_t mSeekPos = 0;

    // Bug12/Bug15修复：seek 后持续丢弃 pts 小于 mSeekPos 的帧（不只丢一帧）
    // 原因：av_seek_frame(BACKWARD) 跳到的是最近关键帧，关键帧 pts 一定 <= 目标位置；
    // flush + 重排序后，receive_frame 返回的前几帧 pts 都可能 < mSeekPos，只丢 1 帧不够
    // -1 表示不丢帧；>=0 表示持续丢弃直到 framePtsUs >= 该值（单位 us）
    int64_t mNeedDropFramesUntilUs = -1;
};

#endif // VIDEODECODER_H

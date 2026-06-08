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
    void play();
    void pause();
    void stop();
    void setState(PlayerState state);
    PlayerState getState();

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
};

#endif // VIDEODECODER_H

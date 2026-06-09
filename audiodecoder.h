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
    void play();
    void pause();
    void stop();
    void setState(PlayerState state);
    PlayerState getState();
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
    QMutex mStateMutex;
    bool   mIsRunning = false;
};

#endif // AUDIODECODER_H

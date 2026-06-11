#ifndef AUDIOPLAYER_H
#define AUDIOPLAYER_H

#include <QObject>
#include <QAudioOutput>
#include <QAudioDeviceInfo>
#include <QThread>
#include <QAtomicInt>

class AudioPlayer : public QObject
{
    Q_OBJECT
public:
    explicit AudioPlayer(QObject *parent = nullptr);
    ~AudioPlayer();

    void play(const QByteArray &data);
    // pause/resume 直接跨线程调用，只操作原子变量（线程安全）
    void pause()  { mPaused.storeRelease(1); }
    void resume() { mPaused.storeRelease(0); }
    // suspendSink/resumeSink 必须在 AudioPlayer 所在线程调用，用 invokeMethod 投递
    Q_INVOKABLE void suspendSink();
    Q_INVOKABLE void resumeSink();
    Q_INVOKABLE void stop();
private:
    QAudioOutput *mAudioSink = nullptr;
    QIODevice *mAudioOutput = nullptr;
    QAtomicInt mPaused{0};   // 原子变量：跨线程直接读写，无需事件循环调度
};

#endif // AUDIOPLAYER_H

#include "audioPlayer.h"
#include <QDebug>

AudioPlayer::AudioPlayer(QObject *parent)
    : QObject{parent}
{
    QAudioFormat format;
    format.setSampleRate(44100);
    format.setChannelCount(2);
    format.setSampleSize(16);
    format.setSampleType(QAudioFormat::SignedInt);
    format.setByteOrder(QAudioFormat::LittleEndian);
    format.setCodec("audio/pcm");

    QAudioDeviceInfo device = QAudioDeviceInfo::defaultOutputDevice();
    if(!device.isFormatSupported(format))
    {
        qDebug() << "audio format is not supported, use default format";
        format = device.preferredFormat();
    }
    mAudioSink = new QAudioOutput(format, this);
    mAudioOutput = mAudioSink->start();
    if(!mAudioOutput)
        qDebug() << "cannnot start audio output";
}

AudioPlayer::~AudioPlayer()
{
    stop();
}

void AudioPlayer::suspendSink()
{
    // 在 AudioPlayer 所在线程调用，暂停声卡硬件输出，立刻静音
    if(mAudioSink && mAudioSink->state() == QAudio::ActiveState)
        mAudioSink->suspend();
}

void AudioPlayer::resumeSink()
{
    // 在 AudioPlayer 所在线程调用，恢复声卡输出
    if(mAudioSink && mAudioSink->state() == QAudio::SuspendedState)
        mAudioSink->resume();
}

void AudioPlayer::play(const QByteArray &data)
{
    if(mPaused.loadAcquire())   // 原子读，主线程写入后此处立刻可见
        return;
    if(!mAudioOutput || data.isEmpty())
        return;

    // QAudioOutput 内部缓冲区满时 write 只会写部分，需要循环写完
    const char *ptr = data.constData();
    int remaining = data.size();
    while(remaining > 0)
    {
        if(mPaused.loadAcquire())  // while 循环中途也检查，避免已入队的帧写一半
            break;
        int written = static_cast<int>(mAudioOutput->write(ptr, remaining));
        if(written <= 0)
        {
            // 缓冲区暂时满了，等 5ms 再重试
            QThread::msleep(5);
            continue;
        }
        ptr += written;
        remaining -= written;
    }
}

void AudioPlayer::stop()
{
    if(mAudioSink)
    {
        mAudioSink->stop();
        delete mAudioSink;
        mAudioSink = nullptr;
    }
    mAudioOutput = nullptr;
    qDebug() << "audio is stopped";
}

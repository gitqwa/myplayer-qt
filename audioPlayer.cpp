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

void AudioPlayer::play(const QByteArray &data)
{
    if(!mAudioOutput || data.isEmpty())
        return;

    // QAudioOutput 内部缓冲区满时 write 只会写部分，需要循环写完
    const char *ptr = data.constData();
    int remaining = data.size();
    while(remaining > 0)
    {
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

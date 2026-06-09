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
    if(mAudioOutput && !data.isEmpty())
    {
        int64_t written = mAudioOutput->write(data.constData(), data.size());
        if(written != data.size())
            qDebug() << "audio is not complete: " << written << "/" << data.size();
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

#ifndef AUDIOPLAYER_H
#define AUDIOPLAYER_H

#include <QObject>
#include <QAudioOutput>
#include <QAudioDeviceInfo>
#include <QThread>

class AudioPlayer : public QObject
{
    Q_OBJECT
public:
    explicit AudioPlayer(QObject *parent = nullptr);
    ~AudioPlayer();

    void play(const QByteArray &data);
    void stop();
private:
    QAudioOutput *mAudioSink = nullptr;
    QIODevice *mAudioOutput = nullptr;

};

#endif // AUDIOPLAYER_H

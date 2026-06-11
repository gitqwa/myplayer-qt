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
    // Bug7修复：增大缓冲区到 64KB（约 370ms @ 44100Hz 16bit stereo），
    // 吸收 Windows 线程调度/信号槽传递的 jitter，防止音频 starvation 导致的杂音
    mAudioSink->setBufferSize(65536);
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
    if(!mAudioSink) return;
    QAudio::State state = mAudioSink->state();
    if(state == QAudio::SuspendedState)
    {
        // pause 后 resume：从暂停态恢复
        mAudioSink->resume();
    }
    else if(state == QAudio::IdleState || state == QAudio::StoppedState)
    {
        // stop 后重新 play：重新启动声卡 IO
        mAudioOutput = mAudioSink->start();
        if(!mAudioOutput)
            qDebug() << "cannot restart audio output in resumeSink";
    }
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
    // 先用原子标志阻断新的 play() 写入（不经过事件队列，立刻生效）
    mPaused.storeRelease(1);

    if(mAudioSink)
    {
        // 停止声卡并重置到 IdleState，下次 resume 时可重新 start()
        mAudioSink->stop();
        // 重新打开 IO Device，使下次 play() 可以正常写入
        mAudioOutput = mAudioSink->start();
        if(!mAudioOutput)
            qDebug() << "cannot restart audio output after stop";
    }
    qDebug() << "audio is stopped";
}

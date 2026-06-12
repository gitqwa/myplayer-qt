#include "widget.h"
#include "ui_widget.h"
#include <QMediaPlayer>
#include <QVideoWidget>
#include <QMediaMetaData>
#include <QVBoxLayout>
#include <QTransform>
#include <QPushButton>
#include <QDebug>
#include <QWindow>
#include <QFileDialog>
#include <QPainter>
#include <QMouseEvent>
#include <QStyleOptionSlider>

// FFmpeg 头文件（C 语言接口，必须用 extern "C" 包裹）
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
}

// 用 FFmpeg 探测视频文件元信息，打印到 qDebug
static void probeVideoInfo(const QString &filePath)
{
    AVFormatContext *fmtCtx = nullptr;
    QByteArray pathBytes = filePath.toLocal8Bit();

    if (avformat_open_input(&fmtCtx, pathBytes.constData(), nullptr, nullptr) < 0) {
        qDebug() << "[FFmpeg] 无法打开文件:" << filePath;
        return;
    }
    if (avformat_find_stream_info(fmtCtx, nullptr) < 0) {
        qDebug() << "[FFmpeg] 无法读取流信息";
        avformat_close_input(&fmtCtx);
        return;
    }

    qDebug() << "========== FFmpeg 视频信息 ==========";
    qDebug() << "文件格式 :" << fmtCtx->iformat->long_name;
    qDebug() << "时长(秒) :" << (fmtCtx->duration / AV_TIME_BASE);
    qDebug() << "码率(kbps):" << (fmtCtx->bit_rate / 1000);
    qDebug() << "流数量   :" << fmtCtx->nb_streams;

    for (unsigned i = 0; i < fmtCtx->nb_streams; ++i) {
        AVStream *stream = fmtCtx->streams[i];
        const AVCodec *codec = avcodec_find_decoder(stream->codecpar->codec_id);
        const char *codecName = codec ? codec->long_name : "unknown";

        if (stream->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
            qDebug() << QString("  [视频流 #%1] 编码: %2  分辨率: %3x%4")
                            .arg(i)
                            .arg(codecName)
                            .arg(stream->codecpar->width)
                            .arg(stream->codecpar->height);
        } else if (stream->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            qDebug() << QString("  [音频流 #%1] 编码: %2  采样率: %3 Hz")
                            .arg(i)
                            .arg(codecName)
                            .arg(stream->codecpar->sample_rate);
        }
    }
    avformat_close_input(&fmtCtx);
}

Widget::Widget(QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::Widget)
{
    ui->setupUi(this);
    ui->widget_video->installEventFilter(this);
    ui->slider->installEventFilter(this);

    mVideoDecoder = new VideoDecoder(this);
    connect(mVideoDecoder, &VideoDecoder::frameReady, this, [=](const QImage &frame)
    {
        mCurrentFrame = frame;
        ui->widget_video->update();
    });

    mAudioDecoder = new AudioDecoder(this);

    // Bug10：关联音视频解码器，让视频以音频时钟为主时钟做同步
    mVideoDecoder->setAudioDecoder(mAudioDecoder);

    // 把 AudioPlayer 放到独立线程，避免 msleep 阻塞主线程导致视频卡顿
    mAudioThread = new QThread(this);
    mAudioPlayer = new AudioPlayer();          // 不能设 parent，否则无法 moveToThread
    mAudioPlayer->moveToThread(mAudioThread);
    mAudioThread->start();
    connect(mAudioThread, &QThread::finished, mAudioPlayer, &QObject::deleteLater);
    connect(mAudioDecoder, &AudioDecoder::audioDataReady,
            mAudioPlayer, &AudioPlayer::play,
            Qt::QueuedConnection);
    connect(ui->btn_start, &QPushButton::clicked, this, [=]()
    {
        if(ui->btn_start->text() == "start")
        {
            openFile();
            play();
        }
        else
        {
            pause();
        }
    });
    connect(ui->btn_stop, &QPushButton::clicked, this, [=]()
    {
        stop();
    });

    mUpdateTimer = new QTimer(this);
    mUpdateTimer->setInterval(100);
    ui->slider->setValue(0);
    connect(mUpdateTimer, &QTimer::timeout, this, &Widget::updateProgressBar);

    connect(ui->slider, &QSlider::sliderPressed, this, &Widget::onProgressBarPressed);
    connect(ui->slider, &QSlider::sliderReleased, this, &Widget::onProgressBarRleased);
    connect(ui->slider, &QSlider::sliderMoved, this, &Widget::onProgressBarMoved);
}

Widget::~Widget()
{
    if(mAudioThread && mAudioThread->isRunning())
    {
        mAudioThread->quit();
        mAudioThread->wait();
    }
    delete ui;
}

bool Widget::eventFilter(QObject *watched, QEvent *event)
{
    if(watched == ui->widget_video && event->type() == QEvent::Paint)
    {
        QPainter painter(ui->widget_video);
        painter.fillRect(ui->widget_video->rect(), Qt::black);

        if(mVideoDecoder->getState() != VideoDecoder::StoppedState)
        {
            if(!mCurrentFrame.isNull())
            {
                QSize targetSize = mCurrentFrame.size().scaled(ui->widget_video->size(), Qt::KeepAspectRatio);
                QRect targetRect(QPoint(0,0), targetSize);
                targetRect.moveCenter(ui->widget_video->rect().center());
                painter.drawImage(targetRect, mCurrentFrame);
            }
        }
        else
        {
            painter.setPen(Qt::white);
            painter.setFont(QFont("Arial", 12, QFont::Bold));
            painter.drawText(ui->widget_video->rect(), Qt::AlignCenter, "STOPPED");
        }
        return true;
    }
    else if(watched == ui->slider && event->type() == QEvent::MouseButtonPress)
    {
        QMouseEvent *mouseEvent = static_cast<QMouseEvent*>(event);
        if(mouseEvent->button() == Qt::LeftButton)
        {
            // 手动构造 QStyleOptionSlider，计算滑块(handle)的矩形区域
            // initStyleOption 是 protected，不能调用，需手动填充关键字段
            QStyleOptionSlider opt;
            opt.initFrom(ui->slider);
            opt.rect         = ui->slider->rect();
            opt.orientation  = ui->slider->orientation();
            opt.minimum      = ui->slider->minimum();
            opt.maximum      = ui->slider->maximum();
            opt.sliderPosition = ui->slider->sliderPosition();
            opt.sliderValue    = ui->slider->value();
            opt.pageStep       = ui->slider->pageStep();
            opt.singleStep     = ui->slider->singleStep();
            opt.tickPosition   = (QSlider::TickPosition)ui->slider->tickPosition();
            opt.tickInterval   = ui->slider->tickInterval();
            opt.upsideDown     = false;
            opt.subControls    = QStyle::SC_SliderHandle;
            opt.activeSubControls = QStyle::SC_None;

            QRect handleRect = ui->slider->style()->subControlRect(
                QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, ui->slider);

            if(!handleRect.contains(mouseEvent->pos()))
            {
                // 点击了轨道（非滑块区域），直接计算位置并跳转
                int64_t range = ui->slider->maximum() - ui->slider->minimum();
                int64_t pos = ui->slider->minimum() + mouseEvent->pos().x() * range / ui->slider->width();
                pos = qBound(static_cast<int64_t>(ui->slider->minimum()),
                             pos,
                             static_cast<int64_t>(ui->slider->maximum()));
                ui->slider->setValue(static_cast<int>(pos));
                onProgressBarClicked(pos);
                return true;  // 拦截：不让 QSlider 自己处理，避免触发 sliderPressed
            }
            // 点击了滑块本身，不拦截，让 sliderPressed/sliderMoved/sliderReleased 信号正常发射
        }
    }
    return false;
}

void Widget::openFile()
{
    if(!mIsFileOpened)
    {
        QString filename = QFileDialog::getOpenFileName(this, "open", "", "*.mp4");
        if(!filename.isEmpty() && mVideoDecoder->openFile(filename) && mAudioDecoder->openFile(filename))
        {
            qDebug() << "open filename: " << filename;
            mIsFileOpened = true;
        }
    }
}

void Widget::play()
{
    ui->btn_start->setText("paused");
    mVideoDecoder->play();
    mAudioDecoder->play();
    mAudioPlayer->resume();   // 原子写，跨线程安全
    // 恢复声卡输出（投递到 AudioPlayer 所在线程执行）
    QMetaObject::invokeMethod(mAudioPlayer, "resumeSink", Qt::QueuedConnection);
    mUpdateTimer->start();
}

void Widget::pause()
{
    ui->btn_start->setText("start");
    mAudioPlayer->pause();    // 原子写，跨线程安全，play() 下次读到直接 return
    // 暂停声卡输出（投递到 AudioPlayer 所在线程执行，清掉硬件缓冲区里的残余音）
    QMetaObject::invokeMethod(mAudioPlayer, "suspendSink", Qt::QueuedConnection);
    mVideoDecoder->pause();
    mAudioDecoder->pause();
    mUpdateTimer->stop();
}

void Widget::stop()
{
    ui->btn_start->setText("start");
    mIsFileOpened = false;
    mVideoDecoder->stop();
    mAudioDecoder->stop();
    // 原子写立刻阻断 play() 的写入（不走事件队列）
    mAudioPlayer->pause();
    // 声卡重置投递到 AudioPlayer 所在线程执行
    QMetaObject::invokeMethod(mAudioPlayer, "stop", Qt::QueuedConnection);
    mCurrentFrame = QImage();
    ui->widget_video->update();
    ui->slider->setValue(0);
    mUpdateTimer->stop();
}

void Widget::seekTo(const int64_t &durPos)
{
    // Bug11修复：seek 场景不走 pause()/play() 路径，避免 mPausedTime 补偿逻辑干扰
    // 思路：只投递 seek 标志给两路解码线程，它们会在 run() 中异步处理
    // 视频 / 音频线程各自 seek 完后会重置自己的时间基准（audioClock、mStartTime），
    // 下一帧的 pts 同步会自动对齐到新位置，不需要主线程做任何额外补偿

    // 如果当前是暂停状态，也通知两路解码器继续跑（否则 run() 一直在 sleep，seek 标志无法被消费）
    bool wasPlaying = (mVideoDecoder->getState() == VideoDecoder::PlayingState);

    // 设置 seek 目标（异步，run() 下次循环会消费）
    mVideoDecoder->seek(durPos);
    mAudioDecoder->seek(durPos);

    // 如果之前暂停着，先恢复两路解码线程，让它们可以消费 seek 标志
    // 如果正在播放，什么都不用做，run() 会自然处理
    if(!wasPlaying)
    {
        // 解码线程需要 PlayingState 才会处理 seek 标志，暂时恢复
        mVideoDecoder->play();
        mAudioDecoder->play();
        mAudioPlayer->resume();
        QMetaObject::invokeMethod(mAudioPlayer, "resumeSink", Qt::QueuedConnection);
        ui->btn_start->setText("paused");
        mUpdateTimer->start();
    }

    ui->slider->setValue(durPos * 100 / mAudioDecoder->getDuration());
    ui->label->setText(formatTime(durPos/1000) + "/" + formatTime(mAudioDecoder->getDuration()/1000));
}

void Widget::updateProgressBar()
{
    if(mAudioDecoder->getState() != AudioDecoder::PlayingState)
        return;
    int64_t curPos = mAudioDecoder->getAudioClock();
    int64_t totalDur = mAudioDecoder->getDuration();
    if(totalDur > 0)
    {
        int slideVal = static_cast<int>(curPos*100/totalDur);
        slideVal = qBound(0, slideVal, 100);
        ui->slider->setValue(slideVal);
        ui->label->setText(formatTime(curPos/1000) + "/" + formatTime(totalDur/1000));
    }
}

void Widget::onProgressBarClicked(const int64_t &pos)
{
    int64_t durPos = mAudioDecoder->getDuration() * pos /100;
    seekTo(durPos);
}

void Widget::onProgressBarPressed()
{
    mIsSeeking = true;
    mUpdateTimer->stop();
    qDebug() << "slide pressed";
}

void Widget::onProgressBarMoved(const int64_t &pos)
{
    if(mIsSeeking)
    {
      int64_t timePos = mAudioDecoder->getDuration() * pos/100;
      ui->label->setText(formatTime(timePos/1000) + "/" + formatTime(mAudioDecoder->getDuration()/1000));
       qDebug() << "slide moved";
    }
}

void Widget::onProgressBarRleased()
{
    if(mIsSeeking)
    {
        int64_t timePos = mAudioDecoder->getDuration() * ui->slider->value() / 100;
        seekTo(timePos);
        mIsSeeking = false;
        mUpdateTimer->start();
         qDebug() << "slide released";
    }
}

QString Widget::formatTime(int64_t ms)
{
    int totalSeconds = ms / 1000;
    int hours = totalSeconds / 3600;
    int minutes = (totalSeconds % 3600) / 60;
    int seconds = totalSeconds % 60;

    if (hours > 0) {
        return QString("%1:%2:%3")
            .arg(hours, 2, 10, QLatin1Char('0'))
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(seconds, 2, 10, QLatin1Char('0'));
    } else {
        return QString("%1:%2")
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(seconds, 2, 10, QLatin1Char('0'));
    }
}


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
    qDebug() << "=====================================";

    avformat_close_input(&fmtCtx);
}

Widget::Widget(QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::Widget)
{
    ui->setupUi(this);

//    QGraphicsScene​ 是容器，存放各种图形项
//    QGraphicsVideoItem​ 是内容，是具体的视频显示项
//    QGraphicsView​ 是观察者，负责显示场景内容
    QMediaPlayer* player = new QMediaPlayer(this);
    scene = new QGraphicsScene(this);
    view = new QGraphicsView(scene);
    videoItem = new QGraphicsVideoItem;

    scene->addItem(videoItem);
    //videoItem->setRotation(90);
    videoItem->setSize(view->size());

    QVBoxLayout *lay = new QVBoxLayout(ui->widget_video);
    lay->setContentsMargins(0,0,0,0);
    lay->addWidget(view);

    player->setVideoOutput(videoItem);
    player->setMedia(QMediaContent(QUrl::fromLocalFile("C:\\Users\\nancy\\Desktop\\video_20250809_142850.mp4")));

    // FFmpeg 探测视频信息（与 QMediaPlayer 共存，不影响播放）
    probeVideoInfo("C:\\Users\\nancy\\Desktop\\video_20250809_142850.mp4");

    // 连接信号，在视频加载后调整大小
    connect(player, &QMediaPlayer::mediaStatusChanged, this,
            [=](QMediaPlayer::MediaStatus status) {
        if (status == QMediaPlayer::LoadedMedia) {
            // 设置视频项大小为场景大小
            //videoItem->setSize(scene->sceneRect().size());
            mIsReady = true;
        }
    });

    connect(ui->btn_start, &QPushButton::clicked, this, [=](){
        qDebug() << "status before click start: " << player->state() << "isready: " << mIsReady;
        if(!mIsReady)
            return;
        if(player->state() == QMediaPlayer::StoppedState || player->state() == QMediaPlayer::PausedState)
        {
            videoItem->setSize(view->viewport()->size());
            player->play();
        }

    });
    connect(ui->btn_stop, &QPushButton::clicked, this, [=](){
        qDebug() << "status before click stop: " << player->state();
        if(player->state() == QMediaPlayer::PlayingState)
        {
            player->pause();
        }
    });
}

Widget::~Widget()
{
    delete ui;
}

void Widget::connectWindowStateSignals()
{
    if(!mConnect)
    {
        connect(windowHandle(), &QWindow::windowStateChanged, this, [=](const Qt::WindowState &state)
        {
            switch(state)
            {
            case Qt::WindowNoState:
                qDebug() << "normal window";
                break;
            case Qt::WindowMinimized:
                qDebug() << "窗口状态: 最小化 (WindowMinimized)";
                break;
            case Qt::WindowMaximized:
                qDebug() << "窗口状态: 最大化 (WindowMaximized)";
                break;
            case Qt::WindowFullScreen:
                qDebug() << "窗口状态: 全屏 (WindowFullScreen)";
                break;
            }
            videoItem->setSize(view->viewport()->size());
        });
        mConnect = true;
        qDebug() << "窗口状态信号连接成功";
    }
}

void Widget::showEvent(QShowEvent *event)
{
    if(!mConnect)
        connectWindowStateSignals();
    QWidget::showEvent(event);
}


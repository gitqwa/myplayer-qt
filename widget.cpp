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


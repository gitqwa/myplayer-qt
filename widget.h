#ifndef WIDGET_H
#define WIDGET_H

#include <QWidget>
#include <QGraphicsView>
#include <QGraphicsScene>
#include <QGraphicsVideoItem>
#include "videodecoder.h"
#include "audiodecoder.h"
#include "audioPlayer.h"

QT_BEGIN_NAMESPACE
namespace Ui { class Widget; }
QT_END_NAMESPACE

class Widget : public QWidget
{
    Q_OBJECT

public:
    Widget(QWidget *parent = nullptr);
    ~Widget();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void openFile();
    void play();
    void pause();
    void stop();

private:
    Ui::Widget *ui;
    bool mIsReady = false;
    bool mConnect =false;
    QGraphicsScene* scene ;
    QGraphicsView* view ;
    QGraphicsVideoItem* videoItem;

    VideoDecoder *mVideoDecoder = nullptr;
    AudioDecoder *mAudioDecoder = nullptr;
    AudioPlayer *mAudioPlayer = nullptr;
    QImage mCurrentFrame;
    bool   mIsFileOpened = false;

};
#endif // WIDGET_H

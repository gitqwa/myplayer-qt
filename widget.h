#ifndef WIDGET_H
#define WIDGET_H

#include <QWidget>
#include <QThread>
#include <QTimer>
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

    //progress bar
    void seekTo(const int64_t &pos);
    void updateProgressBar();
    void onProgressBarClicked(const int64_t &pos);
    void onProgressBarPressed();
    void onProgressBarMoved(const int64_t &pos);
    void onProgressBarRleased();
    QString formatTime(int64_t ms);

private:
    Ui::Widget *ui;

    VideoDecoder *mVideoDecoder = nullptr;
    AudioDecoder *mAudioDecoder = nullptr;
    AudioPlayer  *mAudioPlayer  = nullptr;
    QThread      *mAudioThread  = nullptr;

    QImage mCurrentFrame;
    bool   mIsFileOpened = false;

    QTimer *mUpdateTimer; //for progressbar
    bool   mIsSeeking = false;
};
#endif // WIDGET_H

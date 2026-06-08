#ifndef WIDGET_H
#define WIDGET_H

#include <QWidget>
#include <QGraphicsView>
#include <QGraphicsScene>
#include <QGraphicsVideoItem>
#include "videodecoder.h"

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
    Ui::Widget *ui;
    bool mIsReady = false;
    bool mConnect =false;
    QGraphicsScene* scene ;
    QGraphicsView* view ;
    QGraphicsVideoItem* videoItem;

    VideoDecoder *mDecoder = nullptr;
    QImage mCurrentFrame;
    bool   mIsFileOpened = false;

};
#endif // WIDGET_H

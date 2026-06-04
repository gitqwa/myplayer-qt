#ifndef WIDGET_H
#define WIDGET_H

#include <QWidget>
#include <QGraphicsView>
#include <QGraphicsScene>
#include <QGraphicsVideoItem>

QT_BEGIN_NAMESPACE
namespace Ui { class Widget; }
QT_END_NAMESPACE

class Widget : public QWidget
{
    Q_OBJECT

public:
    Widget(QWidget *parent = nullptr);
    ~Widget();

private:
    void connectWindowStateSignals();
    void showEvent(QShowEvent *event);
    Ui::Widget *ui;
    bool mIsReady = false;
    bool mConnect =false;
    QGraphicsScene* scene ;
    QGraphicsView* view ;
    QGraphicsVideoItem* videoItem;
};
#endif // WIDGET_H

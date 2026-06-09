QT += core gui multimedia multimediawidgets

greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

CONFIG += c++17

# You can make your code fail to compile if it uses deprecated APIs.
# In order to do so, uncomment the following line.
#DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000    # disables all the APIs deprecated before Qt 6.0.0

# ============================================================
# FFmpeg 配置（Windows，路径: C:\ffmpeg）
# ============================================================
FFMPEG_DIR = C:/ffmpeg

INCLUDEPATH += $${FFMPEG_DIR}/include

LIBS += -L$${FFMPEG_DIR}/lib \
        -lavcodec \
        -lavformat \
        -lavutil \
        -lswscale \
        -lswresample

# FFmpeg 头文件使用 C 链接约定
DEFINES += __STDC_CONSTANT_MACROS

SOURCES += \
    audioPlayer.cpp \
    audiodecoder.cpp \
    main.cpp \
    videodecoder.cpp \
    widget.cpp

HEADERS += \
    audioPlayer.h \
    audiodecoder.h \
    videodecoder.h \
    widget.h

FORMS += \
    widget.ui

# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target

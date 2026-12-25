# Copyright (c) 2026
# Author(s): Peter L Jones
# Licensed under AGPL 3.0 or any later version. See COPYING for details.
#
# From a separate build directory:
#   qmake ../test/chatdlg.pro
#   QT_QPA_PLATFORM=offscreen make check

TARGET = chatdlg-test
TEMPLATE = app

CONFIG += qt thread console testcase c++11
CONFIG -= app_bundle

QT += widgets multimedia network testlib

DEFINES += APP_VERSION=\\\"unittest\\\" SERVER_ONLY HAVE_STDINT_H
win32: DEFINES += NOMINMAX

INCLUDEPATH += ../src
UI_DIR = ui

HEADERS += ../src/chatdlg.h ../src/util.h
SOURCES += ../src/chatdlg.cpp ../src/util.cpp tst_chatdlg.cpp
FORMS += ../src/chatdlgbase.ui ../src/aboutdlgbase.ui
RESOURCES += ../src/resources.qrc

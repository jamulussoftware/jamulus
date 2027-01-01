# Copyright (c) 2026
# Author(s):
#  The Jamulus Development Team
# Licensed under AGPL 3.0 or any later version. See COPYING for details.
#
# Build and run from the repository root:
#   mkdir -p build/rawaudio-test && cd build/rawaudio-test
#   qmake ../../test/rawaudio.pro && make -j2 && ./rawaudio-test
# For the pinned baseline without ProcessRawAudio(), overlay the test files and
# add CONFIG+=rawaudio_baseline to qmake to select its test-only adapter.
# For the historical pre-fade branch, add CONFIG+=rawaudio_legacy instead.

TARGET = rawaudio-test
TEMPLATE = app

CONFIG += qt thread console testcase c++11
CONFIG -= app_bundle

QT += network testlib
QT -= gui

DEFINES += APP_VERSION=\\\"unittest\\\" SERVER_ONLY HEADLESS NO_JSON_RPC HAVE_STDINT_H
rawaudio_baseline: DEFINES += RAWAUDIO_BASELINE
rawaudio_legacy: DEFINES += RAWAUDIO_LEGACY

# The channel's unused send path needs the socket, not these tests.
unix {
    QMAKE_CXXFLAGS += -ffunction-sections -fdata-sections
    macx {
        QMAKE_LFLAGS += -Wl,-dead_strip
    } else {
        QMAKE_LFLAGS += -Wl,--gc-sections
    }
}

win32 {
    DEFINES += NOMINMAX
    mingw {
        QMAKE_CXXFLAGS += -ffunction-sections -fdata-sections
        QMAKE_LFLAGS += -Wl,--gc-sections
    } else {
        QMAKE_CXXFLAGS += /Gy
        QMAKE_LFLAGS += /OPT:REF
    }
}

INCLUDEPATH += ../src

HEADERS += ../src/buffer.h \
    ../src/channel.h \
    ../src/protocol.h \
    ../src/util.h \
    rawaudio_receive.h \
    rawaudio_receive_legacy.h

SOURCES += ../src/buffer.cpp \
    ../src/channel.cpp \
    ../src/protocol.cpp \
    ../src/util.cpp \
    tst_rawaudio.cpp

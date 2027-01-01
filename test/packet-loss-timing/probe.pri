# Copyright (c) 2026
# Author(s): The Jamulus Development Team
# Licensed under AGPL 3.0 or any later version. See COPYING for details.

contains(CONFIG, packet_loss_timing) {
    DEFINES += PACKET_LOSS_TIMING
    HEADERS += test/packet-loss-timing/probe.h
    SOURCES += test/packet-loss-timing/probe.cpp
}

# Copyright (c) 2026
# Author(s): The Jamulus Development Team
# Licensed under AGPL 3.0 or any later version. See COPYING for details.

include(Jamulus.pro)
include(test/packet-loss-timing/probe.pri)
contains(CONFIG, packet_loss_timing) {
    OLD_VERSION = $$VERSION
    VERSION = $$replace(VERSION, "-dirty:", ":")
    DEFINES -= APP_VERSION=\\\"$$OLD_VERSION\\\"
    DEFINES += APP_VERSION=\\\"$$VERSION\\\"
}
TARGET = Jamulus

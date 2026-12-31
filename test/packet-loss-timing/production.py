#!/usr/bin/env python3
#
# Copyright (c) 2026
# Author(s): The Jamulus Development Team
# Licensed under AGPL 3.0 or any later version. See COPYING for details.

"""Apply and verify the equivalent production probe overlay on pinned revisions."""

# The embedded C++ anchors are intentionally kept verbatim for exact verification.
# pylint: disable=line-too-long

import argparse
import hashlib
import json
from pathlib import Path
import subprocess


PATHS = ("src/client.cpp", "src/server.cpp", "src/sound/jack/sound.cpp")


def replace(text, old, new):
    """Replace exactly one known production anchor, preserving unrelated source."""
    if text.count(old) != 1:
        raise ValueError(f"expected one anchor, found {text.count(old)}: {old[:100]}")
    return text.replace(old, new, 1)


def include(text, path):
    """Add the probe API only to the isolated checkout."""
    return replace(text, '#include "util.h"', '#include "util.h"\n#include "' + path + '"') \
        if '#include "util.h"' in text else replace(
            text, '#include "sound.h"', '#include "sound.h"\n#include "' + path + '"')


def client(text):
    """Place client callback and adjacent receive spans."""
    text = include(text, "../test/packet-loss-timing/probe.h")
    text = replace(text, "    // process audio data\n    pMyClientObj->ProcessSndCrdAudioData ( psData );",
                   "    // process audio data\n"
                   "    JAMULUS_TIMING_SCOPE ( timingCallback, Client, Callback, psData.Size() / 2, -1, 0, 0, 0 );\n"
                   "    pMyClientObj->ProcessSndCrdAudioData ( psData );")
    anchor = "        const bool bReceiveDataOk = ( Channel.GetData ( vecbyNetwData, iCeltNumCodedBytes ) == GS_BUFFER_OK );"
    text = replace(text, anchor,
                   "        JAMULUS_TIMING_SCOPE ( timingGet, Client, GetData, iOPUSFrameSizeSamples, -1, 0, 0, 0 );\n"
                   "        JAMULUS_TIMING_VALUE ( const PacketLossTiming::Codec timingCodec = CurOpusDecoder != nullptr ? PacketLossTiming::Codec::Opus :\n"
                   "            bRawAudioIsSupported ? PacketLossTiming::Codec::Raw : PacketLossTiming::Codec::Unknown; )\n"
                   "        const EGetDataStat eGetStat = Channel.GetData ( vecbyNetwData, iCeltNumCodedBytes );\n"
                   "        JAMULUS_TIMING_CODEC ( timingGet, static_cast<int> ( eGetStat ), timingCodec );\n"
                   "        const bool bReceiveDataOk = ( eGetStat == GS_BUFFER_OK );")
    if "if ( Channel.ProcessRawAudio" in text:
        anchor = ("            if ( Channel.ProcessRawAudio ( &vecsStereoSndCrd[j], iOPUSFrameSizeSamples, iNumAudioChannels, pCurCodedData ) )\n"
                  "            {\n"
                  "                CChannel::FadeInRawAudio ( &vecsStereoSndCrd[j], iOPUSFrameSizeSamples, iNumAudioChannels );\n"
                  "            }")
        text = replace(text, anchor,
                       "            JAMULUS_TIMING_SCOPE ( timingRaw, Client, ReceiveRaw, iOPUSFrameSizeSamples, -1, 0, 0, 0 );\n" +
                       anchor + "\n            JAMULUS_TIMING_END ( timingRaw, static_cast<int> ( eGetStat ), Raw );")
    elif "Channel.ProcessRawAudio" in text:
        anchor = "            Channel.ProcessRawAudio ( &vecsStereoSndCrd[j], iOPUSFrameSizeSamples, iNumAudioChannels, pCurCodedData );"
        text = replace(text, anchor,
                       "            JAMULUS_TIMING_SCOPE ( timingRaw, Client, ReceiveRaw, iOPUSFrameSizeSamples, -1, 0, 0, 0 );\n"
                       "            " + anchor.strip() + "\n"
                       "            JAMULUS_TIMING_END ( timingRaw, static_cast<int> ( eGetStat ), Raw );")
    else:
        anchor = "            // RAW audio\n            if ( pCurCodedData != nullptr )"
        text = replace(text, anchor,
                       "            // RAW audio\n"
                       "            JAMULUS_TIMING_SCOPE ( timingRaw, Client, ReceiveRaw, iOPUSFrameSizeSamples, -1, 0, 0, 0 );\n"
                       "            if ( pCurCodedData != nullptr )")
        anchor = "                memset ( &vecsStereoSndCrd[j], 0, iCeltNumCodedBytes );\n            }"
        text = replace(text, anchor, anchor + "\n            JAMULUS_TIMING_END ( timingRaw, static_cast<int> ( eGetStat ), Raw );")
    return text


def server(text):
    """Place server callback, global-mutex and channel receive spans."""
    text = include(text, "../test/packet-loss-timing/probe.h")
    anchor = "void CServer::OnTimer()\n{\n"
    text = replace(text, anchor, anchor +
                   "    JAMULUS_TIMING_SCOPE ( timingCallback, Server, Callback, iServerFrameSizeSamples, -1, bUseMultithreading, 0, JAMULUS_TIMING_THREAD() );\n")
    anchor = "        QMutexLocker locker ( &Mutex );\n\n        // first, get number and IDs of connected channels"
    text = replace(text, anchor,
                   "        JAMULUS_TIMING_SCOPE ( timingMutex, Server, ServerMutex, iServerFrameSizeSamples, -1, bUseMultithreading, 0, 0 );\n"
                   "        QMutexLocker locker ( &Mutex );\n"
                   "        JAMULUS_TIMING_END ( timingMutex, -1, Unknown );\n\n"
                   "        // first, get number and IDs of connected channels")
    anchor = "        bUseMT = bUseMultithreading && iNumClients > 0;"
    text = replace(text, anchor, anchor +
                   "\n        JAMULUS_TIMING_FIELD ( timingCallback, clients, iNumClients );\n"
                   "        JAMULUS_TIMING_FIELD ( timingCallback, thread_mode, bUseMT );")
    anchor = "            const EGetDataStat eGetStat = vecChannels[iCurChanID].GetData ( vecvecbyCodedData[iChanCnt], iCeltNumCodedBytes );"
    text = replace(text, anchor,
                   "            JAMULUS_TIMING_SCOPE ( timingGet, Server, GetData, iClientFrameSizeSamples ? iClientFrameSizeSamples : iServerFrameSizeSamples,\n"
                   "                                    iCurChanID, bUseMultithreading, iNumClients, JAMULUS_TIMING_THREAD() );\n"
                   "            JAMULUS_TIMING_VALUE ( const bool bTimingRaw = iCeltNumCodedBytes == static_cast<int> ( sizeof ( int16_t ) * iClientFrameSizeSamples * vecNumAudioChannels[iChanCnt] ); )\n" +
                   anchor + "\n            JAMULUS_TIMING_CODEC ( timingGet, static_cast<int> ( eGetStat ), bTimingRaw ? PacketLossTiming::Codec::Raw : CurOpusDecoder != nullptr ? PacketLossTiming::Codec::Opus : PacketLossTiming::Codec::Unknown );")
    if "if ( vecChannels[iCurChanID].ProcessRawAudio" in text:
        anchor = ("                if ( vecChannels[iCurChanID].ProcessRawAudio ( &vecvecsData[iChanCnt][iOffset],\n"
                  "                                                               iClientFrameSizeSamples,\n"
                  "                                                               vecNumAudioChannels[iChanCnt],\n"
                  "                                                               pCurCodedData ) )\n"
                  "                {\n"
                  "                    veciRawFadeInPos[iChanCnt] = iOffset;\n"
                  "                }")
        text = replace(text, anchor,
                       "                JAMULUS_TIMING_SCOPE ( timingRaw, Server, ReceiveRaw, iClientFrameSizeSamples, iCurChanID, bUseMultithreading, iNumClients, JAMULUS_TIMING_THREAD() );\n" +
                       anchor + "\n                JAMULUS_TIMING_END ( timingRaw, static_cast<int> ( eGetStat ), Raw );")
    elif "vecChannels[iCurChanID].ProcessRawAudio" in text:
        anchor = "                vecChannels[iCurChanID].ProcessRawAudio ( &vecvecsData[iChanCnt][iOffset],"
        text = replace(text, anchor,
                       "                JAMULUS_TIMING_SCOPE ( timingRaw, Server, ReceiveRaw, iClientFrameSizeSamples, iCurChanID, bUseMultithreading, iNumClients, JAMULUS_TIMING_THREAD() );\n" +
                       anchor)
        anchor = "                                                          pCurCodedData );"
        text = replace(text, anchor, anchor + "\n                JAMULUS_TIMING_END ( timingRaw, static_cast<int> ( eGetStat ), Raw );")
    else:
        anchor = ("            else if ( pCurCodedData != nullptr )\n            {\n"
                  "                // copy received raw data stream\n"
                  "                memcpy ( &vecvecsData[iChanCnt][iOffset], pCurCodedData, iCeltNumCodedBytes );\n"
                  "            }\n            else\n            {\n"
                  "                // lost packet - fill with silence\n"
                  "                memset ( &vecvecsData[iChanCnt][iOffset], 0, iCeltNumCodedBytes );\n"
                  "            }")
        text = replace(text, anchor,
                       "            else\n            {\n"
                       "                JAMULUS_TIMING_SCOPE ( timingRaw, Server, ReceiveRaw, iClientFrameSizeSamples, iCurChanID, bUseMultithreading, iNumClients, JAMULUS_TIMING_THREAD() );\n"
                       "                if ( pCurCodedData != nullptr )\n                {\n"
                       "                    // copy received raw data stream\n"
                       "                    memcpy ( &vecvecsData[iChanCnt][iOffset], pCurCodedData, iCeltNumCodedBytes );\n"
                       "                }\n                else\n                {\n"
                       "                    // lost packet - fill with silence\n"
                       "                    memset ( &vecvecsData[iChanCnt][iOffset], 0, iCeltNumCodedBytes );\n"
                       "                }\n                JAMULUS_TIMING_END ( timingRaw, static_cast<int> ( eGetStat ), Raw );\n            }")
    anchor = "bool CServer::PutAudioData ( const CVector<uint8_t>& vecbyRecBuf, const int iNumBytesRead, const CHostAddress& HostAdr, int& iCurChanID )\n{\n    QMutexLocker locker ( &Mutex );"
    text = replace(text, anchor,
                   "bool CServer::PutAudioData ( const CVector<uint8_t>& vecbyRecBuf, const int iNumBytesRead, const CHostAddress& HostAdr, int& iCurChanID )\n{\n"
                   "    JAMULUS_TIMING_SCOPE ( timingPut, Server, PutAudio, iServerFrameSizeSamples, -1, bUseMultithreading, 0, 0 );\n"
                   "    QMutexLocker locker ( &Mutex );\n"
                   "    JAMULUS_TIMING_END ( timingPut, -1, Unknown );")
    return text


def jack(text):
    """Place the outer JACK span and separately count driver xrun callbacks."""
    text = include(text, "../../test/packet-loss-timing/probe.h")
    anchor = "#ifdef WITH_JACK\n"
    text = replace(text, anchor, anchor +
                   "#ifdef PACKET_LOSS_TIMING\n"
                   "int PacketLossTimingXrun ( void* )\n{\n"
                   "    JAMULUS_TIMING_DRIVER();\n"
                   "    return 0;\n}\n#endif\n")
    anchor = "    jack_set_process_callback ( pJackClient, process, this );"
    text = replace(text, anchor, anchor +
                   "\n#ifdef PACKET_LOSS_TIMING\n"
                   "    jack_set_xrun_callback ( pJackClient, PacketLossTimingXrun, nullptr );\n#endif")
    anchor = "    CSound* pSound = static_cast<CSound*> ( arg );\n    int     i;"
    text = replace(text, anchor,
                   "    CSound* pSound = static_cast<CSound*> ( arg );\n    int     i;\n"
                   "    JAMULUS_TIMING_SCOPE ( timingJack, Client, JackCallback, nframes, -1, 0, 0, 0 );")
    return text


def transform(path, text):
    """Return the exact equivalent instrumented source for either pinned revision."""
    return {"src/client.cpp": client, "src/server.cpp": server,
            "src/sound/jack/sound.cpp": jack}[path](text)


def main():
    """Apply or verify the explicit tracked-file overlay in an isolated checkout."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    result = {}
    for path in PATHS:
        target = args.source / path
        text = target.read_text()
        if "test/packet-loss-timing/probe.h" not in text:
            text = transform(path, text)
            if args.apply:
                target.write_text(text)
        else:
            # A second application is a no-op only when the exact current overlay is known.
            original = subprocess.check_output(["git", "show", "HEAD:" + path],
                                               cwd=args.source, text=True)
            if text != transform(path, original):
                raise ValueError("unexpected production overlay change: " + path)
        result[path] = hashlib.sha256(text.encode()).hexdigest()
    print(json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()

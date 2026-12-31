/******************************************************************************\
 * Copyright (c) 2026
 *
 * Author(s):
 *  The Jamulus Development Team
 *
 * Licensed under AGPL 3.0 or any later version. See COPYING for details.
 *
\******************************************************************************/

#pragma once

#include "channel.h"

inline EGetDataStat GetRawAudio ( CChannel& Channel, CVector<uint8_t>& vecbyData, int16_t* psFrame, const int iNumSamples, const int iNumCh )
{
    const int          iNumBytes = iNumSamples * iNumCh * static_cast<int> ( sizeof ( int16_t ) );
    const EGetDataStat eStatus   = Channel.GetData ( vecbyData, iNumBytes );
    const uint8_t*     pbyData   = ( eStatus == GS_BUFFER_OK ) ? &vecbyData[0] : nullptr;

#ifdef RAWAUDIO_BASELINE
    // The pinned main client and server copy valid raw PCM and zero-fill a loss.
    if ( pbyData != nullptr )
    {
        memcpy ( psFrame, pbyData, iNumBytes );
    }
    else
    {
        memset ( psFrame, 0, iNumBytes );
    }
#elif defined( RAW_FADE_IN_SAMPLES )
    if ( Channel.ProcessRawAudio ( psFrame, iNumSamples, iNumCh, pbyData ) )
    {
        CChannel::FadeInRawAudio ( psFrame, iNumSamples, iNumCh );
    }
#else
    Channel.ProcessRawAudio ( psFrame, iNumSamples, iNumCh, pbyData );
#endif

    return eStatus;
}

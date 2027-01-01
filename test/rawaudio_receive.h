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

#ifdef RAWAUDIO_BASELINE
constexpr bool bRawAudioFadeIn      = false;
constexpr int  iRawAudioFadeSamples = 0;
#else
constexpr bool bRawAudioFadeIn      = true;
constexpr int  iRawAudioFadeSamples = RAW_FADE_IN_SAMPLES;
#endif

inline bool ProcessRawAudio ( CChannel& Channel, int16_t* psFrame, const int iNumSamples, const int iNumCh, const uint8_t* pbyData )
{
#ifdef RAWAUDIO_BASELINE
    Q_UNUSED ( Channel );
    Q_UNUSED ( psFrame );
    Q_UNUSED ( iNumSamples );
    Q_UNUSED ( iNumCh );
    Q_UNUSED ( pbyData );
    return false;
#else
    return Channel.ProcessRawAudio ( psFrame, iNumSamples, iNumCh, pbyData );
#endif
}

inline void FadeInRawAudio ( int16_t* psFrame, const int iNumSamples, const int iNumCh )
{
#ifdef RAWAUDIO_BASELINE
    Q_UNUSED ( psFrame );
    Q_UNUSED ( iNumSamples );
    Q_UNUSED ( iNumCh );
#else
    CChannel::FadeInRawAudio ( psFrame, iNumSamples, iNumCh );
#endif
}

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
#else
    if ( ProcessRawAudio ( Channel, psFrame, iNumSamples, iNumCh, pbyData ) )
    {
        FadeInRawAudio ( psFrame, iNumSamples, iNumCh );
    }
#endif

    return eStatus;
}

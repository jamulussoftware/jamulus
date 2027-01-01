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

constexpr bool bRawAudioFadeIn      = false;
constexpr int  iRawAudioFadeSamples = 0;

inline bool ProcessRawAudio ( CChannel& Channel, int16_t* psFrame, const int iNumSamples, const int iNumCh, const uint8_t* pbyData )
{
    Channel.ProcessRawAudio ( psFrame, iNumSamples, iNumCh, pbyData );
    return false;
}

inline void FadeInRawAudio ( int16_t* psFrame, const int iNumSamples, const int iNumCh )
{
    Q_UNUSED ( psFrame );
    Q_UNUSED ( iNumSamples );
    Q_UNUSED ( iNumCh );
}

inline EGetDataStat GetRawAudio ( CChannel& Channel, CVector<uint8_t>& vecbyData, int16_t* psFrame, const int iNumSamples, const int iNumCh )
{
    const int          iNumBytes = iNumSamples * iNumCh * static_cast<int> ( sizeof ( int16_t ) );
    const EGetDataStat eStatus   = Channel.GetData ( vecbyData, iNumBytes );
    const uint8_t*     pbyData   = ( eStatus == GS_BUFFER_OK ) ? &vecbyData[0] : nullptr;

    ProcessRawAudio ( Channel, psFrame, iNumSamples, iNumCh, pbyData );
    return eStatus;
}

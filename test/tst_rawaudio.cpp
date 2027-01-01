/******************************************************************************\
 * Copyright (c) 2026
 *
 * Author(s):
 *  The Jamulus Development Team
 *
 * Licensed under AGPL 3.0 or any later version. See COPYING for details.
 *
\******************************************************************************/

#include <QtTest>
#include <QFile>
#include <QTextStream>
#include <algorithm>
#include <chrono>
#include <memory>
#include <vector>
#include "channel.h"
#ifdef RAWAUDIO_LEGACY
#    include "rawaudio_receive_legacy.h"
#else
#    include "rawaudio_receive.h"
#endif

class CRawAudioChannel : public CChannel
{
public:
    CRawAudioChannel ( const int  iNumSamples,
                       const int  iNumCh,
                       const bool bUseSequence  = true,
                       const int  iJitterFrames = 4,
                       const bool bIsServer     = false ) :
        CChannel ( bIsServer ),
        iBytes ( iNumSamples * iNumCh * sizeof ( int16_t ) ),
        iSamples ( iNumSamples ),
        iChannels ( iNumCh ),
        bSequence ( bUseSequence ),
        vecbyReceive ( iBytes ),
        vecbyPacket ( iBytes + 1 )
    {
        iCeltNumCodedBytes     = iBytes;
        iAudioFrameSizeSamples = iNumSamples;
        bDoAutoSockBufSize     = false;
        SockBuf.Init ( iBytes, iJitterFrames, bUseSequence );
        ResetTimeOutCounter();
    }

#ifndef RAWAUDIO_BASELINE
    void ProcessRawAudio ( int16_t* psFrame, const int iNumSamples, const int iNumCh, const uint8_t* pbyData )
    {
        if ( ::ProcessRawAudio ( *this, psFrame, iNumSamples, iNumCh, pbyData ) )
        {
            ::FadeInRawAudio ( psFrame, iNumSamples, iNumCh );
        }
    }
#endif

    bool Put ( const int16_t* psFrame, const uint8_t iSequence )
    {
        memcpy ( &vecbyPacket[0], psFrame, iBytes );
        if ( bSequence )
        {
            vecbyPacket[iBytes] = iSequence;
        }
        return SockBuf.Put ( vecbyPacket, iBytes + ( bSequence ? 1 : 0 ) );
    }

    bool Get ( int16_t* psFrame )
    {
        const bool bOk = GetData ( vecbyReceive, iBytes ) == GS_BUFFER_OK;

        if ( bOk )
        {
            memcpy ( psFrame, &vecbyReceive[0], iBytes );
        }

        return bOk;
    }

    EGetDataStat Receive ( int16_t* psFrame ) { return GetRawAudio ( *this, vecbyReceive, psFrame, iSamples, iChannels ); }

    void Advance ( const int iFrames )
    {
        for ( int i = 0; i < iFrames; i++ )
        {
            GetData ( vecbyReceive, iBytes );
        }
        ResetTimeOutCounter();
    }

private:
    int              iBytes;
    int              iSamples;
    int              iChannels;
    bool             bSequence;
    CVector<uint8_t> vecbyReceive;
    CVector<uint8_t> vecbyPacket;
};

enum ETimingCase
{
    TIMING_NO_LOSS,
    TIMING_SINGLE_BUFFERED,
    TIMING_SINGLE_UNAVAILABLE,
    TIMING_ALTERNATING,
    TIMING_BURST_2,
    TIMING_BURST_3,
    TIMING_BURST_5,
    TIMING_SUSTAINED,
    TIMING_SIMULTANEOUS,
    TIMING_REORDER_DELAY_WRAP,
    TIMING_NEAR_EMPTY,
    TIMING_FULL,
    TIMING_LEGACY,
    TIMING_ALTERNATING_UNAVAILABLE,
    TIMING_BURST_2_UNAVAILABLE,
    TIMING_BURST_3_UNAVAILABLE,
    TIMING_BURST_5_UNAVAILABLE,
    TIMING_SUSTAINED_UNAVAILABLE
};

constexpr int iTimingWarmup = 128;
constexpr int iTimingCount  = 1024;
constexpr int iTimingPeriod = 16;
constexpr int iTimingJitter = 4;

struct STimingCase
{
    ETimingCase eCase;
    const char* strName;
};

const STimingCase TimingCases[] = { { TIMING_NO_LOSS, "no-loss" },
                                    { TIMING_SINGLE_BUFFERED, "single-buffered" },
                                    { TIMING_SINGLE_UNAVAILABLE, "single-unavailable" },
                                    { TIMING_ALTERNATING, "alternating" },
                                    { TIMING_BURST_2, "burst-2" },
                                    { TIMING_BURST_3, "burst-3" },
                                    { TIMING_BURST_5, "burst-5" },
                                    { TIMING_SUSTAINED, "sustained" },
                                    { TIMING_SIMULTANEOUS, "simultaneous" },
                                    { TIMING_REORDER_DELAY_WRAP, "reorder-delay-wrap" },
                                    { TIMING_NEAR_EMPTY, "near-empty" },
                                    { TIMING_FULL, "full" },
                                    { TIMING_LEGACY, "legacy" },
                                    { TIMING_ALTERNATING_UNAVAILABLE, "alternating-unavailable" },
                                    { TIMING_BURST_2_UNAVAILABLE, "burst-2-unavailable" },
                                    { TIMING_BURST_3_UNAVAILABLE, "burst-3-unavailable" },
                                    { TIMING_BURST_5_UNAVAILABLE, "burst-5-unavailable" },
                                    { TIMING_SUSTAINED_UNAVAILABLE, "sustained-unavailable" } };

int TimingPattern ( const int iFrame, const int iClient, const int iCh )
{
    const int iValue = ( ( iFrame % 4 < 2 ) ? 1200 : 6000 ) + iClient * 100;
    return iCh == 0 ? iValue : -2 * iValue;
}

bool TimingLegacy ( const ETimingCase eCase ) { return eCase == TIMING_FULL || eCase == TIMING_LEGACY; }

int TimingClients ( const ETimingCase eCase ) { return eCase == TIMING_SIMULTANEOUS ? 4 : 1; }

int TimingLosses ( const ETimingCase eCase )
{
    switch ( eCase )
    {
    case TIMING_SINGLE_BUFFERED:
    case TIMING_SINGLE_UNAVAILABLE:
        return 1;
    case TIMING_ALTERNATING:
    case TIMING_ALTERNATING_UNAVAILABLE:
        return 7;
    case TIMING_BURST_2:
    case TIMING_BURST_2_UNAVAILABLE:
        return 2;
    case TIMING_BURST_3:
    case TIMING_BURST_3_UNAVAILABLE:
    case TIMING_SIMULTANEOUS:
    case TIMING_LEGACY:
        return 3;
    case TIMING_BURST_5:
    case TIMING_BURST_5_UNAVAILABLE:
        return 5;
    case TIMING_SUSTAINED:
    case TIMING_SUSTAINED_UNAVAILABLE:
        return 12;
    case TIMING_REORDER_DELAY_WRAP:
        return 2;
    default:
        return 0;
    }
}

int TimingLookAhead ( const ETimingCase eCase )
{
    switch ( eCase )
    {
    case TIMING_ALTERNATING:
        return 7;
    case TIMING_SINGLE_BUFFERED:
    case TIMING_BURST_2:
    case TIMING_BURST_3:
    case TIMING_BURST_5:
    case TIMING_SUSTAINED:
    case TIMING_SIMULTANEOUS:
    case TIMING_REORDER_DELAY_WRAP:
        return 1;
    default:
        return 0;
    }
}

int TimingFadeOpportunities ( const ETimingCase eCase )
{
    switch ( eCase )
    {
    case TIMING_SINGLE_UNAVAILABLE:
    case TIMING_BURST_2_UNAVAILABLE:
    case TIMING_BURST_3_UNAVAILABLE:
    case TIMING_BURST_5_UNAVAILABLE:
    case TIMING_SUSTAINED_UNAVAILABLE:
    case TIMING_REORDER_DELAY_WRAP:
        return 1;
    case TIMING_ALTERNATING_UNAVAILABLE:
        return 7;
    case TIMING_LEGACY:
        return 3;
    default:
        return 0;
    }
}

struct STimingEvent
{
    int  iFrame;
    bool bPresent;
    bool bNextBuffered;
    bool bFadeIn;
};

class CTimingChannel
{
public:
    CTimingChannel ( const ETimingCase eCase, const int iNumSamples, const int iNumCh, const int iClient ) :
        Channel ( iNumSamples, iNumCh, !TimingLegacy ( eCase ), iTimingJitter ),
        eCase ( eCase ),
        iClient ( iClient ),
        iNumSamples ( iNumSamples ),
        iNumCh ( iNumCh ),
        iGetFrame ( eCase == TIMING_REORDER_DELAY_WRAP ? 254 : 0 ),
        iQueuedThrough ( iGetFrame - 1 ),
        bFullPutRejected ( false ),
        bPrepared ( true ),
        vecsOutput ( iNumSamples * iNumCh ),
        vecsPacket ( iNumSamples * iNumCh )
    {
        if ( eCase == TIMING_REORDER_DELAY_WRAP )
        {
            Channel.Advance ( iGetFrame );
        }
    }

    STimingEvent Prepare ( const int iFrame )
    {
        const int    iPhase = iFrame % iTimingPeriod;
        STimingEvent Event  = { iGetFrame, true, false, false };

        if ( eCase == TIMING_SINGLE_BUFFERED || eCase == TIMING_SINGLE_UNAVAILABLE )
        {
            Event.bPresent      = iPhase != 1;
            Event.bNextBuffered = ( eCase == TIMING_SINGLE_BUFFERED && iPhase == 1 );
        }
        else if ( eCase == TIMING_ALTERNATING || eCase == TIMING_ALTERNATING_UNAVAILABLE )
        {
            Event.bPresent      = ( iPhase % 2 == 0 || iPhase == 15 );
            Event.bNextBuffered = ( eCase == TIMING_ALTERNATING && !Event.bPresent );
        }
        else if ( eCase == TIMING_BURST_2 || eCase == TIMING_BURST_3 || eCase == TIMING_BURST_5 || eCase == TIMING_SIMULTANEOUS ||
                  eCase == TIMING_BURST_2_UNAVAILABLE || eCase == TIMING_BURST_3_UNAVAILABLE || eCase == TIMING_BURST_5_UNAVAILABLE )
        {
            const int iBurst    = ( eCase == TIMING_BURST_2 || eCase == TIMING_BURST_2_UNAVAILABLE )
                                      ? 2
                                      : ( ( eCase == TIMING_BURST_5 || eCase == TIMING_BURST_5_UNAVAILABLE ) ? 5 : 3 );
            Event.bPresent      = ( iPhase < 1 || iPhase > iBurst );
            Event.bNextBuffered = ( iPhase == iBurst && eCase != TIMING_BURST_2_UNAVAILABLE && eCase != TIMING_BURST_3_UNAVAILABLE &&
                                    eCase != TIMING_BURST_5_UNAVAILABLE );
        }
        else if ( eCase == TIMING_SUSTAINED || eCase == TIMING_SUSTAINED_UNAVAILABLE )
        {
            Event.bPresent      = ( iPhase < 1 || iPhase > 12 );
            Event.bNextBuffered = ( iPhase == 12 && eCase == TIMING_SUSTAINED );
        }
        else if ( eCase == TIMING_LEGACY )
        {
            Event.bPresent = ( iPhase != 1 && iPhase != 5 && iPhase != 9 );
        }
        else if ( eCase == TIMING_REORDER_DELAY_WRAP )
        {
            if ( iPhase == 1 )
            {
                Event.bPresent      = false;
                Event.bNextBuffered = true;
                Put ( iGetFrame + 1 );
            }
            else if ( iPhase == 2 )
            {
                Event.iFrame = iGetFrame - 1;
                Put ( Event.iFrame );
            }
            else if ( iPhase == 3 )
            {
                // Moving the window backwards for the delayed frame invalidates the earlier queued frame.
                Event.bPresent = false;
            }
        }
        else if ( eCase == TIMING_FULL )
        {
            if ( iFrame == 0 )
            {
                for ( int i = 0; i < iTimingJitter; i++ )
                {
                    Put ( iGetFrame + i );
                }
                bFullPutRejected = !Channel.Put ( &vecsPacket[0], 99 );
            }
            else
            {
                Put ( iGetFrame + iTimingJitter - 1 );
            }
        }

        if ( Event.bNextBuffered && eCase != TIMING_REORDER_DELAY_WRAP )
        {
            Put ( iGetFrame + 1 );
        }
        if ( Event.bPresent && iGetFrame > iQueuedThrough && eCase != TIMING_REORDER_DELAY_WRAP && eCase != TIMING_FULL )
        {
            Put ( iGetFrame );
        }
        if ( eCase == TIMING_REORDER_DELAY_WRAP && iPhase > 2 && iGetFrame > iQueuedThrough )
        {
            Put ( iGetFrame );
        }
        if ( eCase == TIMING_REORDER_DELAY_WRAP && iPhase == 0 )
        {
            Put ( iGetFrame );
        }

        Event.bFadeIn   = Event.bPresent && bEndedInSilence;
        bEndedInSilence = !Event.bPresent && !Event.bNextBuffered;
        return Event;
    }

    EGetDataStat Receive() { return Channel.Receive ( &vecsOutput[0] ); }

    int Expected ( const STimingEvent& Event, const int i, const int iCh ) const
    {
        if ( Event.bPresent )
        {
            const int iValue   = TimingPattern ( Event.iFrame, iClient, iCh );
            const int iFadeLen = std::min ( iNumSamples, iRawAudioFadeSamples );
            if ( bRawAudioFadeIn && Event.bFadeIn && i < iFadeLen )
            {
                return iValue * ( i + 1 ) / iFadeLen;
            }
            return iValue;
        }
#ifdef RAWAUDIO_BASELINE
        Q_UNUSED ( i );
        Q_UNUSED ( iCh );
        return 0;
#else
        const int iTo = Event.bNextBuffered ? TimingPattern ( Event.iFrame + 1, iClient, iCh ) : 0;
        return ( iPrevious[iCh] * ( iNumSamples - i ) + iTo * ( i + 1 ) ) / ( iNumSamples + 1 );
#endif
    }

    void UpdateHistory ( const STimingEvent& Event )
    {
        for ( int iCh = 0; iCh < iNumCh; iCh++ )
        {
            iPrevious[iCh] = Expected ( Event, iNumSamples - 1, iCh );
        }
    }

    void Advance ( const int iFrame )
    {
        if ( eCase != TIMING_REORDER_DELAY_WRAP || iFrame % iTimingPeriod != 2 )
        {
            iGetFrame++;
        }
    }

    bool Matches ( const STimingEvent& Event ) const
    {
        for ( int i = 0; i < iNumSamples; i++ )
        {
            for ( int iCh = 0; iCh < iNumCh; iCh++ )
            {
                if ( vecsOutput[i * iNumCh + iCh] != Expected ( Event, i, iCh ) )
                {
                    return false;
                }
            }
        }
        return true;
    }

    CRawAudioChannel Channel;
    ETimingCase      eCase;
    int              iClient;
    int              iNumSamples;
    int              iNumCh;
    int              iGetFrame;
    int              iQueuedThrough;
    bool             bFullPutRejected;
    bool             bPrepared;
    bool             bEndedInSilence = false;
    int              iPrevious[2]    = {};
    CVector<int16_t> vecsOutput;
    CVector<int16_t> vecsPacket;

private:
    void Put ( const int iFrame )
    {
        for ( int i = 0; i < iNumSamples; i++ )
        {
            for ( int iCh = 0; iCh < iNumCh; iCh++ )
            {
                vecsPacket[i * iNumCh + iCh] = static_cast<int16_t> ( TimingPattern ( iFrame, iClient, iCh ) );
            }
        }
        bPrepared &= Channel.Put ( &vecsPacket[0], static_cast<uint8_t> ( iFrame ) );
        if ( iFrame > iQueuedThrough )
        {
            iQueuedThrough = iFrame;
        }
    }
};

struct STimingSample
{
    qint64 iTimestamp;
    qint64 iDuration;
    int    iFrame;
    int    iSequence;
    int    iClient;
    bool   bPresent;
    bool   bNextBuffered;
    bool   bFadeOpportunity;
};

qint64 TimingPercentile ( std::vector<qint64>& vecSamples, const int iNumerator, const int iDenominator )
{
    return vecSamples[( static_cast<int> ( vecSamples.size() ) * iNumerator + iDenominator - 1 ) / iDenominator - 1];
}

class CTestRawAudio : public QObject
{
    Q_OBJECT

private slots:
    void ReceiveCopiesRawData();
    void ReceiveMissingFrame();
    void ReceiveWithoutSequenceNumbers();
    void RecoveryPcm();
    void Timing_data();
    void Timing();
#ifndef RAWAUDIO_BASELINE
    void InterpolateMono();
    void InterpolateStereo();
    void InterpolateFrameSizes();
    void CopyAndConcealRawFrames();
    void FadeToSilence();
    void FadeInAfterSilence();
    void NoFadeInAfterInterpolation();
    void FadeInLeftToCaller();
    void ResetRawHistory();
    void ResetFadeIn();
    void PeekNextFrame();
    void PeekWithoutSequenceNumbers();
#endif
};

void CTestRawAudio::ReceiveCopiesRawData()
{
    for ( int iNumCh = 1; iNumCh <= 2; iNumCh++ )
    {
        for ( int iNumSamples : { SYSTEM_FRAME_SIZE_SAMPLES, DOUBLE_SYSTEM_FRAME_SIZE_SAMPLES } )
        {
            CRawAudioChannel Channel ( iNumSamples, iNumCh );
            CVector<int16_t> vecsFrame ( iNumSamples * iNumCh, -1 );
            CVector<int16_t> vecsPacket ( iNumSamples * iNumCh );

            for ( int i = 0; i < vecsPacket.Size(); i++ )
            {
                vecsPacket[i] = static_cast<int16_t> ( i - 100 );
            }

            QVERIFY ( Channel.Put ( &vecsPacket[0], 0 ) );
            QCOMPARE ( Channel.Receive ( &vecsFrame[0] ), GS_BUFFER_OK );
            QVERIFY ( Channel.IsConnected() );
            QVERIFY ( memcmp ( &vecsFrame[0], &vecsPacket[0], iNumSamples * iNumCh * sizeof ( int16_t ) ) == 0 );
        }
    }
}

void CTestRawAudio::ReceiveMissingFrame()
{
    for ( int iNumCh = 1; iNumCh <= 2; iNumCh++ )
    {
        for ( int iNumSamples : { SYSTEM_FRAME_SIZE_SAMPLES, DOUBLE_SYSTEM_FRAME_SIZE_SAMPLES } )
        {
            for ( bool bNextBuffered : { false, true } )
            {
                CRawAudioChannel Channel ( iNumSamples, iNumCh );
                CVector<int16_t> vecsFrame ( iNumSamples * iNumCh, -1 );
                CVector<int16_t> vecsPrevious ( iNumSamples * iNumCh );
                CVector<int16_t> vecsNext ( iNumSamples * iNumCh );

                for ( int iCh = 0; iCh < iNumCh; iCh++ )
                {
                    for ( int i = 0; i < iNumSamples; i++ )
                    {
                        vecsPrevious[i * iNumCh + iCh] = ( iCh == 0 ) ? 1200 : -2400;
                        vecsNext[i * iNumCh + iCh]     = ( iCh == 0 ) ? 6000 : -12000;
                    }
                }

                QVERIFY ( Channel.Put ( &vecsPrevious[0], 0 ) );
                QCOMPARE ( Channel.Receive ( &vecsFrame[0] ), GS_BUFFER_OK );
                if ( bNextBuffered )
                {
                    QVERIFY ( Channel.Put ( &vecsNext[0], 2 ) );
                }
                QCOMPARE ( Channel.Receive ( &vecsFrame[0] ), GS_BUFFER_UNDERRUN );
                QVERIFY ( Channel.IsConnected() );

                for ( int iCh = 0; iCh < iNumCh; iCh++ )
                {
                    for ( int i = 0; i < iNumSamples; i++ )
                    {
#ifdef RAWAUDIO_BASELINE
                        QCOMPARE ( vecsFrame[i * iNumCh + iCh], int16_t ( 0 ) );
#else
                        const int iFrom = ( iCh == 0 ) ? 1200 : -2400;
                        const int iTo   = bNextBuffered ? ( ( iCh == 0 ) ? 6000 : -12000 ) : 0;
                        QCOMPARE ( vecsFrame[i * iNumCh + iCh], int16_t ( ( iFrom * ( iNumSamples - i ) + iTo * ( i + 1 ) ) / ( iNumSamples + 1 ) ) );
#endif
                    }
                }

                if ( bNextBuffered )
                {
                    QCOMPARE ( Channel.Receive ( &vecsFrame[0] ), GS_BUFFER_OK );
                    QVERIFY ( memcmp ( &vecsFrame[0], &vecsNext[0], iNumSamples * iNumCh * sizeof ( int16_t ) ) == 0 );
                }
                else
                {
                    QCOMPARE ( Channel.Receive ( &vecsFrame[0] ), GS_BUFFER_UNDERRUN );
                }
            }
        }
    }
}

void CTestRawAudio::ReceiveWithoutSequenceNumbers()
{
    for ( int iNumCh = 1; iNumCh <= 2; iNumCh++ )
    {
        for ( int iNumSamples : { SYSTEM_FRAME_SIZE_SAMPLES, DOUBLE_SYSTEM_FRAME_SIZE_SAMPLES } )
        {
            CRawAudioChannel Channel ( iNumSamples, iNumCh, false );
            CVector<int16_t> vecsFrame ( iNumSamples * iNumCh, -1 );
            CVector<int16_t> vecsPacket ( iNumSamples * iNumCh, 1200 );

            QVERIFY ( Channel.Put ( &vecsPacket[0], 0 ) );
            QCOMPARE ( Channel.Receive ( &vecsFrame[0] ), GS_BUFFER_OK );
            QCOMPARE ( Channel.Receive ( &vecsFrame[0] ), GS_BUFFER_UNDERRUN );
            QVERIFY ( Channel.IsConnected() );

            for ( int i = 0; i < iNumSamples; i++ )
            {
                for ( int iCh = 0; iCh < iNumCh; iCh++ )
                {
#ifdef RAWAUDIO_BASELINE
                    QCOMPARE ( vecsFrame[i * iNumCh + iCh], int16_t ( 0 ) );
#else
                    QCOMPARE ( vecsFrame[i * iNumCh + iCh], int16_t ( 1200 * ( iNumSamples - i ) / ( iNumSamples + 1 ) ) );
#endif
                }
            }

            for ( int i = 0; i < iRawAudioFadeSamples * iNumCh; i++ )
            {
                vecsPacket[i] = static_cast<int16_t> ( 1200 * ( i / iNumCh + 1 ) / std::max ( 1, iRawAudioFadeSamples ) );
            }
            CVector<int16_t> vecsSent ( iNumSamples * iNumCh, 1200 );
            QVERIFY ( Channel.Put ( &vecsSent[0], 1 ) );
            QCOMPARE ( Channel.Receive ( &vecsFrame[0] ), GS_BUFFER_OK );
            QVERIFY ( memcmp ( &vecsFrame[0], &vecsPacket[0], iNumSamples * iNumCh * sizeof ( int16_t ) ) == 0 );
        }
    }
}

void CTestRawAudio::RecoveryPcm()
{
    const ETimingCase Cases[] = { TIMING_NO_LOSS,
                                  TIMING_SINGLE_BUFFERED,
                                  TIMING_SINGLE_UNAVAILABLE,
                                  TIMING_ALTERNATING,
                                  TIMING_ALTERNATING_UNAVAILABLE,
                                  TIMING_BURST_2,
                                  TIMING_BURST_2_UNAVAILABLE,
                                  TIMING_BURST_3,
                                  TIMING_BURST_3_UNAVAILABLE,
                                  TIMING_BURST_5,
                                  TIMING_BURST_5_UNAVAILABLE,
                                  TIMING_SUSTAINED,
                                  TIMING_SUSTAINED_UNAVAILABLE,
                                  TIMING_LEGACY };

    for ( const ETimingCase eCase : Cases )
    {
        for ( int iNumSamples : { SYSTEM_FRAME_SIZE_SAMPLES, DOUBLE_SYSTEM_FRAME_SIZE_SAMPLES } )
        {
            for ( int iNumCh = 1; iNumCh <= 2; iNumCh++ )
            {
                CTimingChannel Channel ( eCase, iNumSamples, iNumCh, 0 );
                int            iOpportunities = 0;
                int            iRecovered     = 0;

                for ( int iFrame = 0; iFrame < iTimingPeriod * 2; iFrame++ )
                {
                    const STimingEvent Event = Channel.Prepare ( iFrame );
                    QCOMPARE ( Channel.Receive(), Event.bPresent ? GS_BUFFER_OK : GS_BUFFER_UNDERRUN );
                    QVERIFY ( Channel.Channel.IsConnected() );
                    QVERIFY ( Channel.Matches ( Event ) );
                    if ( Event.bFadeIn )
                    {
                        iOpportunities++;
                        const int iLast = ( iNumSamples - 1 ) * iNumCh;
                        for ( int iCh = 0; iCh < iNumCh; iCh++ )
                        {
                            const int iRaw = TimingPattern ( Event.iFrame, 0, iCh );
                            if ( bRawAudioFadeIn )
                            {
                                QCOMPARE ( Channel.vecsOutput[iCh], static_cast<int16_t> ( iRaw / std::max ( 1, iRawAudioFadeSamples ) ) );
                                QCOMPARE ( Channel.vecsOutput[( iRawAudioFadeSamples - 1 ) * iNumCh + iCh], static_cast<int16_t> ( iRaw ) );
                            }
                            else
                            {
                                QCOMPARE ( Channel.vecsOutput[iCh], static_cast<int16_t> ( iRaw ) );
                            }
                            QCOMPARE ( Channel.vecsOutput[iLast + iCh], static_cast<int16_t> ( iRaw ) );
                        }
                    }
                    if ( Event.bPresent && iFrame > 0 && !Event.bFadeIn )
                    {
                        iRecovered++;
                    }
                    Channel.UpdateHistory ( Event );
                    Channel.Advance ( iFrame );
                }
                QVERIFY ( Channel.bPrepared );
                QCOMPARE ( iOpportunities, TimingFadeOpportunities ( eCase ) * 2 );
                QVERIFY ( iRecovered > 0 );
            }
        }
    }
}

void CTestRawAudio::Timing_data()
{
    QTest::addColumn<int> ( "scenario" );
    QTest::addColumn<int> ( "samples" );
    QTest::addColumn<int> ( "channels" );

    for ( const STimingCase& Case : TimingCases )
    {
        for ( int iNumSamples : { SYSTEM_FRAME_SIZE_SAMPLES, DOUBLE_SYSTEM_FRAME_SIZE_SAMPLES } )
        {
            for ( int iNumCh = 1; iNumCh <= 2; iNumCh++ )
            {
                const QString strName = QString ( "%1-%2-%3" ).arg ( Case.strName ).arg ( iNumSamples ).arg ( iNumCh );
                QTest::newRow ( strName.toUtf8().constData() ) << static_cast<int> ( Case.eCase ) << iNumSamples << iNumCh;
            }
        }
    }
}

void CTestRawAudio::Timing()
{
    QFETCH ( int, scenario );
    QFETCH ( int, samples );
    QFETCH ( int, channels );

    const ETimingCase eCase     = static_cast<ETimingCase> ( scenario );
    const int         iClients  = TimingClients ( eCase );
    const qint64      iDeadline = static_cast<qint64> ( samples ) * 1000000000 / SYSTEM_SAMPLE_RATE_HZ;
    const int         iTotal    = iTimingWarmup + iTimingCount;
    const QString     strName   = TimingCases[scenario].strName;
    const QString     strPath   = QString ( "rawaudio-timing-%1-%2-%3.jsonl" ).arg ( strName ).arg ( samples ).arg ( channels );
    std::vector<std::unique_ptr<CTimingChannel>> vecChannels;
    std::vector<STimingSample>                   vecSamples ( iTimingCount * iClients );
    std::vector<EGetDataStat>                    vecStatuses ( iTotal * iClients );
    std::vector<bool>                            vecExpected ( iTotal * iClients );
    std::vector<qint64>                          vecDurations ( iTimingCount * iClients );
    bool                                         bConnected = true;
    bool                                         bOccupancy = true;

    for ( int iClient = 0; iClient < iClients; iClient++ )
    {
        vecChannels.emplace_back ( new CTimingChannel ( eCase, samples, channels, iClient ) );
    }

    for ( int iFrame = 0; iFrame < iTotal; iFrame++ )
    {
        STimingEvent Events[4];
        for ( int iClient = 0; iClient < iClients; iClient++ )
        {
            Events[iClient] = vecChannels[iClient]->Prepare ( iFrame );
            if ( eCase == TIMING_NEAR_EMPTY || eCase == TIMING_FULL )
            {
                const int iExpected = eCase == TIMING_NEAR_EMPTY ? 1 : iTimingJitter;
                bOccupancy &= ( vecChannels[iClient]->iQueuedThrough - vecChannels[iClient]->iGetFrame + 1 == iExpected );
            }
        }

        for ( int iClient = 0; iClient < iClients; iClient++ )
        {
            CTimingChannel& Channel = *vecChannels[iClient];
            const int       iIndex  = iFrame * iClients + iClient;
            EGetDataStat    eStatus;
            if ( iFrame < iTimingWarmup )
            {
                eStatus = Channel.Receive();
            }
            else
            {
                const auto Start      = std::chrono::steady_clock::now();
                eStatus               = Channel.Receive();
                const auto End        = std::chrono::steady_clock::now();
                const int  iSample    = ( iFrame - iTimingWarmup ) * iClients + iClient;
                const auto iDuration  = std::chrono::duration_cast<std::chrono::nanoseconds> ( End - Start ).count();
                vecSamples[iSample]   = { std::chrono::duration_cast<std::chrono::nanoseconds> ( Start.time_since_epoch() ).count(),
                                          iDuration,
                                          iFrame,
                                          Events[iClient].iFrame,
                                          iClient,
                                          Events[iClient].bPresent,
                                          Events[iClient].bNextBuffered,
                                          Events[iClient].bFadeIn };
                vecDurations[iSample] = iDuration;
            }
            vecStatuses[iIndex] = eStatus;
            vecExpected[iIndex] = Events[iClient].bPresent;
            bConnected &= Channel.Channel.IsConnected();

            if ( iFrame == 1 || ( eCase == TIMING_REORDER_DELAY_WRAP && iFrame == 3 ) || iFrame == iTotal - 1 )
            {
                QVERIFY ( Channel.Matches ( Events[iClient] ) );
            }
            Channel.UpdateHistory ( Events[iClient] );
        }
        for ( int iClient = 0; iClient < iClients; iClient++ )
        {
            vecChannels[iClient]->Advance ( iFrame );
        }
    }

    QVERIFY ( bConnected );
    QVERIFY ( bOccupancy );
    for ( int iClient = 0; iClient < iClients; iClient++ )
    {
        QVERIFY ( vecChannels[iClient]->bPrepared );
        if ( eCase == TIMING_FULL )
        {
            QVERIFY ( vecChannels[iClient]->bFullPutRejected );
        }
    }
    int iPresent   = 0;
    int iMissing   = 0;
    int iLookAhead = 0;
    int iFade      = 0;
    for ( int i = 0; i < iTotal * iClients; i++ )
    {
        QCOMPARE ( vecStatuses[i], vecExpected[i] ? GS_BUFFER_OK : GS_BUFFER_UNDERRUN );
        if ( i >= iTimingWarmup * iClients )
        {
            iPresent += vecExpected[i] ? 1 : 0;
            iMissing += vecExpected[i] ? 0 : 1;
        }
    }
    for ( const STimingSample& Sample : vecSamples )
    {
        iLookAhead += Sample.bNextBuffered ? 1 : 0;
        iFade += Sample.bFadeOpportunity ? 1 : 0;
    }
    QCOMPARE ( iMissing, iTimingCount / iTimingPeriod * TimingLosses ( eCase ) * iClients );
    QCOMPARE ( iLookAhead, iTimingCount / iTimingPeriod * TimingLookAhead ( eCase ) * iClients );
    QCOMPARE ( iFade, iTimingCount / iTimingPeriod * TimingFadeOpportunities ( eCase ) * iClients );

    QFile File ( strPath );
    QVERIFY2 ( File.open ( QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text ), qPrintable ( File.errorString() ) );
    QTextStream Output ( &File );
    for ( const STimingSample& Sample : vecSamples )
    {
        Output << "{\"timestamp_ns\":" << Sample.iTimestamp << ",\"duration_ns\":" << Sample.iDuration << ",\"deadline_ns\":" << iDeadline
               << ",\"overrun\":" << ( Sample.iDuration > iDeadline ? "true" : "false" ) << ",\"case\":\"" << strName
               << "\",\"network_frame_samples\":" << samples << ",\"audio_channels\":" << channels << ",\"jitter_frames\":" << iTimingJitter
               << ",\"client\":" << Sample.iClient << ",\"frame\":" << Sample.iFrame << ",\"sequence\":" << ( Sample.iSequence & 255 )
               << ",\"status\":\"" << ( Sample.bPresent ? "ok" : "underrun" )
               << "\",\"next_buffered\":" << ( Sample.bNextBuffered ? "true" : "false" )
               << ",\"fade_opportunity\":" << ( Sample.bFadeOpportunity ? "true" : "false" ) << "}\n";
    }
    Output.flush();
    QCOMPARE ( File.error(), QFileDevice::NoError );
    File.close();

    std::sort ( vecDurations.begin(), vecDurations.end() );
    const int iOverruns = static_cast<int> (
        std::count_if ( vecDurations.begin(), vecDurations.end(), [iDeadline] ( const qint64 iValue ) { return iValue > iDeadline; } ) );
    qInfo().noquote() << QString ( "timing case=%1 samples=%2 channels=%3 clients=%4 jitter=%5 warmup=%6 count=%7 present=%8 missing=%9 "
                                   "look_ahead=%10 deadline_ns=%11 p99_ns=%12 p99.9_ns=%13 max_ns=%14 overruns=%15 file=%16 "
                                   "fade_opportunities=%17" )
                             .arg ( strName )
                             .arg ( samples )
                             .arg ( channels )
                             .arg ( iClients )
                             .arg ( iTimingJitter )
                             .arg ( iTimingWarmup )
                             .arg ( vecDurations.size() )
                             .arg ( iPresent )
                             .arg ( iMissing )
                             .arg ( iLookAhead )
                             .arg ( iDeadline )
                             .arg ( TimingPercentile ( vecDurations, 99, 100 ) )
                             .arg ( TimingPercentile ( vecDurations, 999, 1000 ) )
                             .arg ( vecDurations.back() )
                             .arg ( iOverruns )
                             .arg ( strPath )
                             .arg ( iFade );
}

#ifndef RAWAUDIO_BASELINE
void CTestRawAudio::InterpolateMono()
{
    CRawAudioChannel Channel ( 3, 1 );
    int16_t          sFrame[3] = { -1, -1, -1 };
    const int16_t    sFrom[3]  = { 0, 0, -8 };
    const int16_t    sTo[3]    = { 8, 0, 0 };

    Channel.ProcessRawAudio ( sFrame, 3, 1, reinterpret_cast<const uint8_t*> ( sFrom ) );
    QVERIFY ( Channel.Put ( sTo, 1 ) );
    QVERIFY ( !Channel.Get ( sFrame ) );
    Channel.ProcessRawAudio ( sFrame, 3, 1, nullptr );

    QCOMPARE ( sFrame[0], int16_t ( -4 ) );
    QCOMPARE ( sFrame[1], int16_t ( 0 ) );
    QCOMPARE ( sFrame[2], int16_t ( 4 ) );
    QVERIFY ( Channel.Get ( sFrame ) );
    QCOMPARE ( sFrame[0], int16_t ( 8 ) );
}

void CTestRawAudio::InterpolateStereo()
{
    CRawAudioChannel Channel ( 3, 2 );
    int16_t          sFrame[6] = {};
    const int16_t    sFrom[6]  = { 0, 0, 0, 0, -32768, 32767 };
    const int16_t    sTo[6]    = { 32767, -32768, 0, 0, 0, 0 };

    Channel.ProcessRawAudio ( sFrame, 3, 2, reinterpret_cast<const uint8_t*> ( sFrom ) );
    QVERIFY ( Channel.Put ( sTo, 1 ) );
    QVERIFY ( !Channel.Get ( sFrame ) );
    Channel.ProcessRawAudio ( sFrame, 3, 2, nullptr );

    QCOMPARE ( sFrame[0], int16_t ( -16384 ) );
    QCOMPARE ( sFrame[1], int16_t ( 16383 ) );
    QCOMPARE ( sFrame[2], int16_t ( 0 ) );
    QCOMPARE ( sFrame[3], int16_t ( 0 ) );
    QCOMPARE ( sFrame[4], int16_t ( 16383 ) );
    QCOMPARE ( sFrame[5], int16_t ( -16384 ) );
}

void CTestRawAudio::InterpolateFrameSizes()
{
    for ( int iNumCh = 1; iNumCh <= 2; iNumCh++ )
    {
        for ( int iNumSamples : { SYSTEM_FRAME_SIZE_SAMPLES, DOUBLE_SYSTEM_FRAME_SIZE_SAMPLES } )
        {
            CRawAudioChannel Channel ( iNumSamples, iNumCh );
            CVector<int16_t> vecsFrame ( iNumCh * iNumSamples, -1 );
            CVector<int16_t> vecsPacket ( iNumCh * iNumSamples, 0 );
            const int16_t    sSample[2] = { 1000, -2000 };

            for ( int iCh = 0; iCh < iNumCh; iCh++ )
            {
                vecsPacket[( iNumSamples - 1 ) * iNumCh + iCh] = sSample[iCh];
                vecsPacket[iCh]                                = sSample[iCh];
            }
            Channel.ProcessRawAudio ( &vecsFrame[0], iNumSamples, iNumCh, reinterpret_cast<const uint8_t*> ( &vecsPacket[0] ) );
            QVERIFY ( Channel.Put ( &vecsPacket[0], 1 ) );
            QVERIFY ( !Channel.Get ( &vecsFrame[0] ) );
            Channel.ProcessRawAudio ( &vecsFrame[0], iNumSamples, iNumCh, nullptr );

            for ( int i = 0; i < iNumSamples; i++ )
            {
                for ( int iCh = 0; iCh < iNumCh; iCh++ )
                {
                    QCOMPARE ( vecsFrame[i * iNumCh + iCh], sSample[iCh] );
                }
            }
        }
    }
}

void CTestRawAudio::CopyAndConcealRawFrames()
{
    CRawAudioChannel Channel ( 2, 1 );
    int16_t          sFrame[2] = {};
    const int16_t    sFirst[2] = { 10, 20 };
    const int16_t    sNext[2]  = { 50, 60 };

    Channel.ProcessRawAudio ( sFrame, 2, 1, reinterpret_cast<const uint8_t*> ( sFirst ) );
    QCOMPARE ( sFrame[0], int16_t ( 10 ) );
    QCOMPARE ( sFrame[1], int16_t ( 20 ) );

    QVERIFY ( !Channel.Get ( sFrame ) );
    Channel.ProcessRawAudio ( sFrame, 2, 1, nullptr );
    QCOMPARE ( sFrame[0], int16_t ( 13 ) );
    QCOMPARE ( sFrame[1], int16_t ( 6 ) );

    QVERIFY ( Channel.Put ( sNext, 2 ) );
    QVERIFY ( !Channel.Get ( sFrame ) );
    Channel.ProcessRawAudio ( sFrame, 2, 1, nullptr );
    QCOMPARE ( sFrame[0], int16_t ( 20 ) );
    QCOMPARE ( sFrame[1], int16_t ( 35 ) );
    QVERIFY ( Channel.Get ( sFrame ) );
    Channel.ProcessRawAudio ( sFrame, 2, 1, reinterpret_cast<const uint8_t*> ( sNext ) );
    QCOMPARE ( sFrame[0], int16_t ( 50 ) );
    QCOMPARE ( sFrame[1], int16_t ( 60 ) );
}

void CTestRawAudio::FadeToSilence()
{
    for ( int iNumCh = 1; iNumCh <= 2; iNumCh++ )
    {
        for ( int iNumSamples : { SYSTEM_FRAME_SIZE_SAMPLES, DOUBLE_SYSTEM_FRAME_SIZE_SAMPLES } )
        {
            CRawAudioChannel Channel ( iNumSamples, iNumCh );
            CVector<int16_t> vecsFrame ( iNumCh * iNumSamples, -1 );
            CVector<int16_t> vecsPacket ( iNumCh * iNumSamples, 0 );
            const int16_t    sSample[2] = { 20, -20 };

            for ( int iCh = 0; iCh < iNumCh; iCh++ )
            {
                vecsPacket[( iNumSamples - 1 ) * iNumCh + iCh] = sSample[iCh];
            }
            Channel.ProcessRawAudio ( &vecsFrame[0], iNumSamples, iNumCh, reinterpret_cast<const uint8_t*> ( &vecsPacket[0] ) );
            QVERIFY ( !Channel.Get ( &vecsFrame[0] ) );
            Channel.ProcessRawAudio ( &vecsFrame[0], iNumSamples, iNumCh, nullptr );

            for ( int iCh = 0; iCh < iNumCh; iCh++ )
            {
                QCOMPARE ( vecsFrame[iCh], int16_t ( iCh == 0 ? 19 : -19 ) );
                for ( int i = 1; i < iNumSamples; i++ )
                {
                    QVERIFY ( qAbs ( vecsFrame[i * iNumCh + iCh] ) <= qAbs ( vecsFrame[( i - 1 ) * iNumCh + iCh] ) );
                }
                QCOMPARE ( vecsFrame[( iNumSamples - 1 ) * iNumCh + iCh], int16_t ( 0 ) );
            }

            for ( int iFrame = 0; iFrame < 2; iFrame++ )
            {
                QVERIFY ( !Channel.Get ( &vecsFrame[0] ) );
                Channel.ProcessRawAudio ( &vecsFrame[0], iNumSamples, iNumCh, nullptr );
                for ( int i = 0; i < vecsFrame.Size(); i++ )
                {
                    QCOMPARE ( vecsFrame[i], int16_t ( 0 ) );
                }
            }
        }
    }
}

void CTestRawAudio::FadeInAfterSilence()
{
    if ( !bRawAudioFadeIn )
    {
        QSKIP ( "historical pre-fade branch has no recovery fade" );
    }
    for ( int iNumCh = 1; iNumCh <= 2; iNumCh++ )
    {
        for ( int iNumSamples : { 2, SYSTEM_FRAME_SIZE_SAMPLES, DOUBLE_SYSTEM_FRAME_SIZE_SAMPLES } )
        {
            CRawAudioChannel Channel ( iNumSamples, iNumCh );
            CVector<int16_t> vecsFrame ( iNumCh * iNumSamples, -1 );
            CVector<int16_t> vecsPacket ( iNumCh * iNumSamples, 0 );
            const int16_t    sSample[2] = { 32767, -32768 };
            const int        iFadeLen   = std::min ( iNumSamples, iRawAudioFadeSamples );

            for ( int i = 0; i < vecsPacket.Size(); i++ )
            {
                vecsPacket[i] = sSample[i % iNumCh];
            }

            // the next frame has not arrived, so the lost frame ends in silence
            QVERIFY ( !Channel.Get ( &vecsFrame[0] ) );
            Channel.ProcessRawAudio ( &vecsFrame[0], iNumSamples, iNumCh, nullptr );

            // only the first received frame is faded in, and it reaches full level
            for ( int iFrame = 0; iFrame < 2; iFrame++ )
            {
                Channel.ProcessRawAudio ( &vecsFrame[0], iNumSamples, iNumCh, reinterpret_cast<const uint8_t*> ( &vecsPacket[0] ) );

                for ( int i = 0; i < iNumSamples; i++ )
                {
                    for ( int iCh = 0; iCh < iNumCh; iCh++ )
                    {
                        const int iGain = ( iFrame == 0 ) ? std::min ( i + 1, iFadeLen ) : iFadeLen;
                        QCOMPARE ( vecsFrame[i * iNumCh + iCh], static_cast<int16_t> ( sSample[iCh] * iGain / iFadeLen ) );
                    }
                }
            }
        }
    }
}

void CTestRawAudio::NoFadeInAfterInterpolation()
{
    if ( !bRawAudioFadeIn )
    {
        QSKIP ( "historical pre-fade branch has no recovery fade" );
    }
    CRawAudioChannel Channel ( 2, 1 );
    int16_t          sFrame[2] = {};
    const int16_t    sNext[2]  = { 1000, -1000 };

    // two frames are lost, the next frame arrives before the second one is concealed
    QVERIFY ( !Channel.Get ( sFrame ) );
    Channel.ProcessRawAudio ( sFrame, 2, 1, nullptr );
    QVERIFY ( Channel.Put ( sNext, 2 ) );
    QVERIFY ( !Channel.Get ( sFrame ) );
    Channel.ProcessRawAudio ( sFrame, 2, 1, nullptr );

    QVERIFY ( Channel.Get ( sFrame ) );
    Channel.ProcessRawAudio ( sFrame, 2, 1, reinterpret_cast<const uint8_t*> ( sNext ) );
    QCOMPARE ( sFrame[0], sNext[0] );
    QCOMPARE ( sFrame[1], sNext[1] );
}

void CTestRawAudio::FadeInLeftToCaller()
{
    if ( !bRawAudioFadeIn )
    {
        QSKIP ( "historical pre-fade branch has no recovery fade flag" );
    }
    CRawAudioChannel Channel ( 2, 1, true, 4, true );
    int16_t          sFrame[2] = {};
    const int16_t    sNext[2]  = { 1000, -1000 };
    const uint8_t*   pbyNext   = reinterpret_cast<const uint8_t*> ( sNext );

    // the recorder takes the frame before it is faded in
    QVERIFY ( !Channel.Get ( sFrame ) );
    QVERIFY ( !::ProcessRawAudio ( Channel, sFrame, 2, 1, nullptr ) );
    QVERIFY ( ::ProcessRawAudio ( Channel, sFrame, 2, 1, pbyNext ) );
    QCOMPARE ( sFrame[0], sNext[0] );
    QCOMPARE ( sFrame[1], sNext[1] );
    QVERIFY ( !::ProcessRawAudio ( Channel, sFrame, 2, 1, pbyNext ) );
}

void CTestRawAudio::ResetRawHistory()
{
    CRawAudioChannel Channel ( 2, 2 );
    int16_t          sFrame[4] = {};
    const int16_t    sFrom[4]  = { 0, 0, 90, -90 };
    const int16_t    sTo[4]    = { 30, -30, 0, 0 };

    Channel.ProcessRawAudio ( sFrame, 2, 2, reinterpret_cast<const uint8_t*> ( sFrom ) );
    Channel.SetEnable ( false );
    Channel.ResetTimeOutCounter();
    QVERIFY ( Channel.Put ( sTo, 1 ) );
    QVERIFY ( !Channel.Get ( sFrame ) );
    Channel.ProcessRawAudio ( sFrame, 2, 2, nullptr );
    QCOMPARE ( sFrame[0], int16_t ( 10 ) );
    QCOMPARE ( sFrame[1], int16_t ( -10 ) );
    QCOMPARE ( sFrame[2], int16_t ( 20 ) );
    QCOMPARE ( sFrame[3], int16_t ( -20 ) );
}

void CTestRawAudio::ResetFadeIn()
{
    if ( !bRawAudioFadeIn )
    {
        QSKIP ( "historical pre-fade branch has no recovery fade" );
    }
    const int16_t sNext[2] = { 1000, -1000 };

    for ( int iReset = 0; iReset < 3; iReset++ )
    {
        CRawAudioChannel Channel ( 2, 1, true, 4, iReset == 2 ); // only a server acts on received transport properties
        int16_t          sFrame[2] = {};

        QVERIFY ( !Channel.Get ( sFrame ) );
        Channel.ProcessRawAudio ( sFrame, 2, 1, nullptr );

        switch ( iReset )
        {
        case 0:
            Channel.SetEnable ( false );
            break;

        case 1:
            Channel.SetAudioStreamProperties ( CT_OPUS, 8, FRAME_SIZE_FACTOR_PREFERRED, 2 );
            break;

        default:
            Channel.OnNetTranspPropsReceived (
                CNetworkTransportProps ( 9, FRAME_SIZE_FACTOR_PREFERRED, 2, SYSTEM_SAMPLE_RATE_HZ, CT_OPUS, NF_WITH_COUNTER, 0 ) );
            break;
        }

        Channel.ProcessRawAudio ( sFrame, 2, 1, reinterpret_cast<const uint8_t*> ( sNext ) );
        QCOMPARE ( sFrame[0], sNext[0] );
        QCOMPARE ( sFrame[1], sNext[1] );
    }
}

void CTestRawAudio::PeekNextFrame()
{
    CNetBuf          Buf;
    CVector<uint8_t> vecbyOut ( 2 );
    CVector<uint8_t> vecbyPacket ( 3 );
    const uint8_t*   pbyData = nullptr;

    QVERIFY ( !Buf.PeekNextValid ( pbyData ) );
    Buf.Init ( 2, 3, true );
    vecbyPacket[0] = 0x12;
    vecbyPacket[1] = 0x34;
    vecbyPacket[2] = 1;
    QVERIFY ( Buf.Put ( vecbyPacket, 3 ) );
    QVERIFY ( !Buf.PeekNextValid ( pbyData ) );

    QVERIFY ( !Buf.Get ( vecbyOut, 2 ) );
    QVERIFY ( Buf.PeekNextValid ( pbyData ) );
    QVERIFY ( pbyData != nullptr );
    QCOMPARE ( pbyData[0], uint8_t ( 0x12 ) );
    QCOMPARE ( pbyData[1], uint8_t ( 0x34 ) );
    QVERIFY ( Buf.PeekNextValid ( pbyData ) );
    QVERIFY ( Buf.Get ( vecbyOut, 2 ) );
    QCOMPARE ( vecbyOut[0], uint8_t ( 0x12 ) );
    QCOMPARE ( vecbyOut[1], uint8_t ( 0x34 ) );
    QVERIFY ( !Buf.PeekNextValid ( pbyData ) );

    vecbyPacket[0] = 0x56;
    vecbyPacket[2] = 3;
    QVERIFY ( Buf.Put ( vecbyPacket, 3 ) );
    QVERIFY ( !Buf.Get ( vecbyOut, 2 ) );
    QVERIFY ( Buf.PeekNextValid ( pbyData ) );
    QCOMPARE ( pbyData[0], uint8_t ( 0x56 ) );
    QVERIFY ( Buf.Get ( vecbyOut, 2 ) );
    QVERIFY ( !Buf.PeekNextValid ( pbyData ) );
}

void CTestRawAudio::PeekWithoutSequenceNumbers()
{
    CNetBuf          Buf;
    CVector<uint8_t> vecbyData ( 2, 0x12 );
    const uint8_t*   pbyData = nullptr;

    Buf.Init ( 2, 3, false );
    QVERIFY ( Buf.Put ( vecbyData, 2 ) );
    QVERIFY ( !Buf.PeekNextValid ( pbyData ) );
    QVERIFY ( Buf.Get ( vecbyData, 2 ) );
    QVERIFY ( !Buf.PeekNextValid ( pbyData ) );

    CNetBuf Sim ( true );
    Sim.Init ( 2, 3, true );
    QVERIFY ( !Sim.PeekNextValid ( pbyData ) );
}
#endif

QTEST_GUILESS_MAIN ( CTestRawAudio )

#include "tst_rawaudio.moc"

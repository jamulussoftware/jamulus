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
#include "channel.h"

class CRawAudioChannel : public CChannel
{
public:
    CRawAudioChannel ( const int iNumSamples, const int iNumCh ) : CChannel ( false ), iBytes ( iNumSamples * iNumCh * sizeof ( int16_t ) )
    {
        iCeltNumCodedBytes = iBytes;
        SockBuf.Init ( iBytes, 4, true );
        ResetTimeOutCounter();
    }

    bool Put ( const int16_t* psFrame, const uint8_t iSequence )
    {
        CVector<uint8_t> vecbyPacket ( iBytes + 1 );
        memcpy ( &vecbyPacket[0], psFrame, iBytes );
        vecbyPacket[iBytes] = iSequence;
        return SockBuf.Put ( vecbyPacket, iBytes + 1 );
    }

    bool Get ( int16_t* psFrame )
    {
        CVector<uint8_t> vecbyFrame ( iBytes );
        const bool       bOk = GetData ( vecbyFrame, iBytes ) == GS_BUFFER_OK;

        if ( bOk )
        {
            memcpy ( psFrame, &vecbyFrame[0], iBytes );
        }

        return bOk;
    }

private:
    int iBytes;
};

class CTestRawAudio : public QObject
{
    Q_OBJECT

private slots:
    void InterpolateMono();
    void InterpolateStereo();
    void InterpolateFrameSizes();
    void CopyAndConcealRawFrames();
    void FadeToSilence();
    void ResetRawHistory();
    void PeekNextFrame();
    void PeekWithoutSequenceNumbers();
};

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

QTEST_GUILESS_MAIN ( CTestRawAudio )

#include "tst_rawaudio.moc"

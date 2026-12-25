/******************************************************************************\
 * Copyright (c) 2004-2026
 *
 * Author(s):
 *  Volker Fischer
 *
 * As of Jamulus 3.12.1dev (commit eb172d47): All new source code contributions must be licensed
 * under AGPL 3.0 or any later version.
 *
 * Existing code: Code contributed before 3.12.1dev (commit eb172d47) was licensed under GPL 2.0+.
 * This code will be licensed under GPL 3.0 (or any later version) from
 * 3.12.1dev (commit eb172d47).  When distributed as part of Jamulus, the AGPL 3.0 terms govern
 * the combined work, including network use provisions.
 *
 ******************************************************************************
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Affero General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * ---------------------------------------------------------------------------
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
\******************************************************************************/

#include "sound.h"

/* Definitions ****************************************************************/
// Names of the entries which select the device chosen as system default. These
// are our own names, not names reported by CoreAudio: they are shown in the
// device lists and are also stored in the settings file, which is why they are
// not translated. Every other entry is the device name as CoreAudio reports it.
// The combined name of the "both directions are system default" case is the one
// which was used when input and output were selected together so that settings
// written by any version since 3.4.3 are still valid.
static const QString strSystemDefaultInDevName    = "System Default In Device";
static const QString strSystemDefaultOutDevName   = "System Default Out Device";
static const QString strSystemDefaultInOutDevName = "System Default In/Out Devices";

// separators used for combining the input and output device name
static const QString strDevNameInPrefix  = "in: ";
static const QString strDevNameOutPrefix = "/out: ";

/* Implementation *************************************************************/
CSound::CSound ( void ( *fpNewProcessCallback ) ( CVector<short>& psData, void* arg ), void* arg, const bool, const QString& ) :
    CSoundBase ( "CoreAudio", fpNewProcessCallback, arg ),
    midiClient ( static_cast<MIDIClientRef> ( NULL ) ),
    midiInPortRef ( static_cast<MIDIPortRef> ( NULL ) )
{
    // Apple Mailing Lists: Subject: GUI Apps should set kAudioHardwarePropertyRunLoop
    // in the HAL, From: Jeff Moore, Date: Fri, 6 Dec 2002
    // Most GUI applciations have several threads on which they receive
    // notifications already, so the having the HAL's thread around is wasteful.
    // Here is what you should do: On the thread you want the HAL to use for
    // notifications (for most apps, this will be the main thread), add the
    // following lines of code:
    // tell the HAL to use the current thread as it's run loop
    CFRunLoopRef               theRunLoop = CFRunLoopGetCurrent();
    AudioObjectPropertyAddress property   = { kAudioHardwarePropertyRunLoop, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMaster };

    AudioObjectSetPropertyData ( kAudioObjectSystemObject, &property, 0, NULL, sizeof ( CFRunLoopRef ), &theRunLoop );

    // initial query for available input/output sound devices in the system
    GetAvailableInOutDevices();

    // init device IDs as unknown
    CurrentAudioInputDeviceID  = 0;
    CurrentAudioOutputDeviceID = 0;
    iNumInChan                 = 0;
    iNumInChanPlusAddChan      = 0;
    iNumOutChan                = 0;
    iSelInputLeftChannel       = 0;
    iSelInputRightChannel      = 0;
    iSelOutputLeftChannel      = 0;
    iSelOutputRightChannel     = 0;
}

CSound::~CSound()
{
    // Ensure MIDI resources are properly cleaned up
    DestroyMIDIPort(); // This will destroy the port if it exists

    // Explicitly destroy the client if it exists
    if ( midiClient != static_cast<MIDIClientRef> ( NULL ) )
    {
        OSStatus result = MIDIClientDispose ( midiClient );
        if ( result != noErr )
        {
            qWarning() << "Failed to dispose CoreAudio MIDI client in destructor. Error code:" << result;
        }
        midiClient = static_cast<MIDIClientRef> ( NULL );
    }
}

void CSound::GetAvailableInOutDevices()
{
    UInt32                     iPropertySize = 0;
    AudioObjectPropertyAddress stPropertyAddress;

    stPropertyAddress.mScope   = kAudioObjectPropertyScopeGlobal;
    stPropertyAddress.mElement = kAudioObjectPropertyElementMaster;

    // first get property size of devices array and allocate memory
    stPropertyAddress.mSelector = kAudioHardwarePropertyDevices;

    AudioObjectGetPropertyDataSize ( kAudioObjectSystemObject, &stPropertyAddress, 0, NULL, &iPropertySize );

    CVector<AudioDeviceID> vAudioDevices ( iPropertySize );

    // now actually query all devices present in the system
    AudioObjectGetPropertyData ( kAudioObjectSystemObject, &stPropertyAddress, 0, NULL, &iPropertySize, &vAudioDevices[0] );

    // calculate device count based on size of returned data array
    const UInt32 iDeviceCount = iPropertySize / sizeof ( AudioDeviceID );

    // always add the system default device as first entry of each list
    lNumInDevs                        = 0;
    lNumOutDevs                       = 0;
    strInputDeviceNames[lNumInDevs]   = strSystemDefaultInDevName;
    strOutputDeviceNames[lNumOutDevs] = strSystemDefaultOutDevName;

    iPropertySize               = sizeof ( AudioDeviceID );
    stPropertyAddress.mSelector = kAudioHardwarePropertyDefaultInputDevice;

    if ( AudioObjectGetPropertyData ( kAudioObjectSystemObject, &stPropertyAddress, 0, NULL, &iPropertySize, &audioInputDevice[lNumInDevs] ) )
    {
        throw CGenErr ( tr ( "No sound card is available in your system. "
                             "CoreAudio input AudioHardwareGetProperty call failed." ) );
    }

    iPropertySize               = sizeof ( AudioDeviceID );
    stPropertyAddress.mSelector = kAudioHardwarePropertyDefaultOutputDevice;

    if ( AudioObjectGetPropertyData ( kAudioObjectSystemObject, &stPropertyAddress, 0, NULL, &iPropertySize, &audioOutputDevice[lNumOutDevs] ) )
    {
        throw CGenErr ( tr ( "No sound card is available in the system. "
                             "CoreAudio output AudioHardwareGetProperty call failed." ) );
    }

    lNumInDevs++;  // next input device
    lNumOutDevs++; // next output device

    // add the detected devices to the input and/or the output list (a device
    // which offers both directions shows up in both lists)
    for ( UInt32 i = 0; i < iDeviceCount; i++ )
    {
        QString strDeviceName;
        bool    bIsInput;
        bool    bIsOutput;

        GetAudioDeviceInfos ( vAudioDevices[i], strDeviceName, bIsInput, bIsOutput );

        if ( bIsInput && ( lNumInDevs < MAX_NUMBER_SOUND_CARDS ) )
        {
            strInputDeviceNames[lNumInDevs] = strDeviceName;
            audioInputDevice[lNumInDevs]    = vAudioDevices[i];

            lNumInDevs++; // next input device
        }

        if ( bIsOutput && ( lNumOutDevs < MAX_NUMBER_SOUND_CARDS ) )
        {
            strOutputDeviceNames[lNumOutDevs] = strDeviceName;
            audioOutputDevice[lNumOutDevs]    = vAudioDevices[i];

            lNumOutDevs++; // next output device
        }
    }
}

QStringList CSound::GetInputDevNames()
{
    QMutexLocker locker ( &Mutex );

    // note that the device list is refreshed whenever a driver is loaded
    QStringList slDevNames;

    for ( int iDev = 0; iDev < lNumInDevs; iDev++ )
    {
        slDevNames << strInputDeviceNames[iDev];
    }

    return slDevNames;
}

QStringList CSound::GetOutputDevNames()
{
    QMutexLocker locker ( &Mutex );

    // note that the device list is refreshed whenever a driver is loaded
    QStringList slDevNames;

    for ( int iDev = 0; iDev < lNumOutDevs; iDev++ )
    {
        slDevNames << strOutputDeviceNames[iDev];
    }

    return slDevNames;
}

QString CSound::GetInputDev()
{
    QMutexLocker locker ( &Mutex );

    return strCurInDevName;
}

QString CSound::GetOutputDev()
{
    QMutexLocker locker ( &Mutex );

    return strCurOutDevName;
}

QString CSound::SetInOutDev ( const QString& strInDevName, const QString& strOutDevName )
{
    // the base class handles the device change based on the combined name
    return SetDev ( ComposeDevName ( strInDevName, strOutDevName ) );
}

QString CSound::ComposeDevName ( const QString& strInDevName, const QString& strOutDevName )
{
    // if both directions use the system default device, use the legacy combined
    // name ("System Default In/Out Devices") so that the settings stay compatible
    if ( ( strInDevName.compare ( strSystemDefaultInDevName ) == 0 ) && ( strOutDevName.compare ( strSystemDefaultOutDevName ) == 0 ) )
    {
        return strSystemDefaultInOutDevName;
    }

    return strDevNameInPrefix + strInDevName + strDevNameOutPrefix + strOutDevName;
}

int CSound::FindDevIdx ( const QString strDevNames[], const long lNumDevices, const QString& strDevName ) const
{
    for ( int i = 0; i < lNumDevices; i++ )
    {
        if ( strDevNames[i].compare ( strDevName ) == 0 )
        {
            return i;
        }
    }

    return INVALID_INDEX;
}

bool CSound::SplitAndResolveDevName ( const QString& strDevName, int& iInDevIdx, int& iOutDevIdx ) const
{
    iInDevIdx  = INVALID_INDEX;
    iOutDevIdx = INVALID_INDEX;

    if ( strDevName.compare ( strSystemDefaultInOutDevName ) == 0 )
    {
        // legacy name of the combined system default entry
        iInDevIdx  = FindDevIdx ( strInputDeviceNames, lNumInDevs, strSystemDefaultInDevName );
        iOutDevIdx = FindDevIdx ( strOutputDeviceNames, lNumOutDevs, strSystemDefaultOutDevName );
    }
    else if ( strDevName.startsWith ( strDevNameInPrefix ) )
    {
        const int iInPrefixLen  = static_cast<int> ( strDevNameInPrefix.length() );
        const int iOutPrefixLen = static_cast<int> ( strDevNameOutPrefix.length() );

        // a device name may itself contain the separator, therefore try all
        // occurrences until both parts resolve to an available device
        int iSepPos = static_cast<int> ( strDevName.indexOf ( strDevNameOutPrefix, iInPrefixLen ) );

        while ( ( iSepPos >= 0 ) && ( ( iInDevIdx == INVALID_INDEX ) || ( iOutDevIdx == INVALID_INDEX ) ) )
        {
            iInDevIdx = FindDevIdx ( strInputDeviceNames, lNumInDevs, strDevName.mid ( iInPrefixLen, iSepPos - iInPrefixLen ) );

            iOutDevIdx = FindDevIdx ( strOutputDeviceNames, lNumOutDevs, strDevName.mid ( iSepPos + iOutPrefixLen ) );

            iSepPos = static_cast<int> ( strDevName.indexOf ( strDevNameOutPrefix, iSepPos + 1 ) );
        }
    }

    return ( iInDevIdx != INVALID_INDEX ) && ( iOutDevIdx != INVALID_INDEX );
}

void CSound::GetAudioDeviceInfos ( const AudioDeviceID DeviceID, QString& strDeviceName, bool& bIsInput, bool& bIsOutput )
{
    UInt32                     iPropertySize;
    AudioObjectPropertyAddress stPropertyAddress;

    // init return values
    bIsInput  = false;
    bIsOutput = false;

    // check if device is input or output or both (is that possible?)
    stPropertyAddress.mSelector = kAudioDevicePropertyStreams;
    stPropertyAddress.mElement  = kAudioObjectPropertyElementMaster;

    // input check
    iPropertySize            = 0;
    stPropertyAddress.mScope = kAudioDevicePropertyScopeInput;

    AudioObjectGetPropertyDataSize ( DeviceID, &stPropertyAddress, 0, NULL, &iPropertySize );

    bIsInput = ( iPropertySize > 0 ); // check if any input streams are available

    // output check
    iPropertySize            = 0;
    stPropertyAddress.mScope = kAudioDevicePropertyScopeOutput;

    AudioObjectGetPropertyDataSize ( DeviceID, &stPropertyAddress, 0, NULL, &iPropertySize );

    bIsOutput = ( iPropertySize > 0 ); // check if any output streams are available

    // get property name
    CFStringRef sPropertyStringValue = NULL;

    stPropertyAddress.mSelector = kAudioObjectPropertyName;
    stPropertyAddress.mScope    = kAudioObjectPropertyScopeGlobal;
    iPropertySize               = sizeof ( CFStringRef );

    AudioObjectGetPropertyData ( DeviceID, &stPropertyAddress, 0, NULL, &iPropertySize, &sPropertyStringValue );

    // convert string
    if ( !ConvertCFStringToQString ( sPropertyStringValue, strDeviceName ) )
    {
        // use a default name in case the conversion did not succeed
        strDeviceName = "UNKNOWN";
    }
}

int CSound::CountChannels ( AudioDeviceID devID, bool isInput )
{
    OSStatus err;
    UInt32   propSize;
    int      result = 0;

    if ( isInput )
    {
        vecNumInBufChan.Init ( 0 );
    }
    else
    {
        vecNumOutBufChan.Init ( 0 );
    }

    // it seems we have multiple buffers where each buffer has only one channel,
    // in that case we assume that each input channel has its own buffer
    AudioObjectPropertyScope theScope = isInput ? kAudioDevicePropertyScopeInput : kAudioDevicePropertyScopeOutput;

    AudioObjectPropertyAddress theAddress = { kAudioDevicePropertyStreamConfiguration, theScope, 0 };

    AudioObjectGetPropertyDataSize ( devID, &theAddress, 0, NULL, &propSize );

    AudioBufferList* buflist = (AudioBufferList*) malloc ( propSize );

    err = AudioObjectGetPropertyData ( devID, &theAddress, 0, NULL, &propSize, buflist );

    if ( !err )
    {
        for ( UInt32 i = 0; i < buflist->mNumberBuffers; ++i )
        {
            // The correct value mNumberChannels for an AudioBuffer can be derived from the mChannelsPerFrame
            // and the interleaved flag. For non interleaved formats, mNumberChannels is always 1.
            // For interleaved formats, mNumberChannels is equal to mChannelsPerFrame.
            result += buflist->mBuffers[i].mNumberChannels;

            if ( isInput )
            {
                vecNumInBufChan.Add ( buflist->mBuffers[i].mNumberChannels );
            }
            else
            {
                vecNumOutBufChan.Add ( buflist->mBuffers[i].mNumberChannels );
            }
        }
    }
    free ( buflist );

    return result;
}

QString CSound::LoadAndInitializeDriver ( QString strDriverName, bool )
{
    // secure device list access
    QMutexLocker locker ( &Mutex );

    // reload the list of available sound devices
    GetAvailableInOutDevices();

    // find the input and output device index from the given combined name
    int iInDevIdx;
    int iOutDevIdx;

    // if one of the selected devices was not found, return an error message
    if ( !SplitAndResolveDevName ( strDriverName, iInDevIdx, iOutDevIdx ) )
    {
        return tr ( "The currently selected audio device is no longer present. Please check your audio device." );
    }

    // check device capabilities if they fulfill our requirements: the output
    // device is only checked if the input device check passed and the selection
    // is only applied if both passed, so that the first error is the one reported
    QString strStat = CheckInputDeviceCapabilities ( iInDevIdx );

    if ( strStat.isEmpty() )
    {
        strStat = CheckOutputDeviceCapabilities ( iOutDevIdx );
    }

    if ( strStat.isEmpty() )
    {
        ApplyDeviceSelection ( iInDevIdx, iOutDevIdx );
    }

    return strStat;
}

QVector<CDriverInitError> CSound::LoadAndInitializeFirstValidDriver ( const bool )
{
    // secure device list access
    QMutexLocker locker ( &Mutex );

    // reload the list of available sound devices
    GetAvailableInOutDevices();

    // since the input and the output device are independent of each other, we
    // can search for a usable device per direction instead of trying all
    // possible combinations
    QVector<CDriverInitError> vErrorList;

    int iValidInDevIdx  = INVALID_INDEX;
    int iValidOutDevIdx = INVALID_INDEX;

    for ( int iInDevIdx = 0; ( iInDevIdx < lNumInDevs ) && ( iValidInDevIdx == INVALID_INDEX ); iInDevIdx++ )
    {
        const QString strCurError = CheckInputDeviceCapabilities ( iInDevIdx );

        if ( strCurError.isEmpty() )
        {
            iValidInDevIdx = iInDevIdx;
        }
        else
        {
            vErrorList.append ( CDriverInitError ( strInputDeviceNames[iInDevIdx], strCurError ) );
        }
    }

    for ( int iOutDevIdx = 0; ( iOutDevIdx < lNumOutDevs ) && ( iValidOutDevIdx == INVALID_INDEX ); iOutDevIdx++ )
    {
        const QString strCurError = CheckOutputDeviceCapabilities ( iOutDevIdx );

        if ( strCurError.isEmpty() )
        {
            iValidOutDevIdx = iOutDevIdx;
        }
        else
        {
            vErrorList.append ( CDriverInitError ( strOutputDeviceNames[iOutDevIdx], strCurError ) );
        }
    }

    if ( ( iValidInDevIdx != INVALID_INDEX ) && ( iValidOutDevIdx != INVALID_INDEX ) )
    {
        ApplyDeviceSelection ( iValidInDevIdx, iValidOutDevIdx );

        // empty error list shows that init was successful
        vErrorList.clear();
    }

    return vErrorList;
}

void CSound::SetDeviceNotifications ( const AudioDeviceID DeviceID, const bool bEnable )
{
    AudioObjectPropertyAddress stPropertyAddress;

    stPropertyAddress.mElement = kAudioObjectPropertyElementMaster;
    stPropertyAddress.mScope   = kAudioObjectPropertyScopeGlobal;

    const AudioObjectPropertySelector aSelectors[] = { kAudioDevicePropertyDeviceHasChanged, kAudioDevicePropertyDeviceIsAlive };

    for ( const AudioObjectPropertySelector eSelector : aSelectors )
    {
        stPropertyAddress.mSelector = eSelector;

        if ( bEnable )
        {
            AudioObjectAddPropertyListener ( DeviceID, &stPropertyAddress, deviceNotification, this );
        }
        else
        {
            AudioObjectRemovePropertyListener ( DeviceID, &stPropertyAddress, deviceNotification, this );
        }
    }
}

void CSound::ApplyDeviceSelection ( const int iInDevIdx, const int iOutDevIdx )
{
    const AudioDeviceID NewAudioInputDeviceID  = audioInputDevice[iInDevIdx];
    const AudioDeviceID NewAudioOutputDeviceID = audioOutputDevice[iOutDevIdx];
    const AudioDeviceID OldAudioInputDeviceID  = CurrentAudioInputDeviceID;
    const AudioDeviceID OldAudioOutputDeviceID = CurrentAudioOutputDeviceID;

    // compare the device IDs and not the device names: the device behind an
    // entry can change while its name stays the same, i.e. for the system
    // default entry when the driver is reloaded after the default device was
    // changed in macOS
    const bool bInDevChanged  = ( NewAudioInputDeviceID != OldAudioInputDeviceID );
    const bool bOutDevChanged = ( NewAudioOutputDeviceID != OldAudioOutputDeviceID );

    // store the names of the selected devices in any case since the same device
    // may now be addressed by another entry (i.e. by its name instead of by the
    // system default entry)
    strCurInDevName  = strInputDeviceNames[iInDevIdx];
    strCurOutDevName = strOutputDeviceNames[iOutDevIdx];
    strCurDevName    = ComposeDevName ( strCurInDevName, strCurOutDevName );

    if ( !bInDevChanged && !bOutDevChanged )
    {
        // nothing else to do since the notifications are already registered
        return;
    }

    // the system default device notifications only have to be registered once
    const bool bRegisterSystemNotifications = ( OldAudioInputDeviceID == 0 ) && ( OldAudioOutputDeviceID == 0 );

    // store IDs of the selected devices
    CurrentAudioInputDeviceID  = NewAudioInputDeviceID;
    CurrentAudioOutputDeviceID = NewAudioOutputDeviceID;

    // One device can serve both directions, in which case CoreAudio keeps one
    // single registration for it. The notifications are therefore managed per
    // device ID: they are only removed from a device which is no longer used by
    // either direction and only added to a device which was not in use before.
    if ( ( OldAudioInputDeviceID != 0 ) && ( OldAudioInputDeviceID != NewAudioInputDeviceID ) && ( OldAudioInputDeviceID != NewAudioOutputDeviceID ) )
    {
        SetDeviceNotifications ( OldAudioInputDeviceID, false );
    }

    if ( ( OldAudioOutputDeviceID != 0 ) && ( OldAudioOutputDeviceID != OldAudioInputDeviceID ) &&
         ( OldAudioOutputDeviceID != NewAudioInputDeviceID ) && ( OldAudioOutputDeviceID != NewAudioOutputDeviceID ) )
    {
        SetDeviceNotifications ( OldAudioOutputDeviceID, false );
    }

    if ( ( NewAudioInputDeviceID != OldAudioInputDeviceID ) && ( NewAudioInputDeviceID != OldAudioOutputDeviceID ) )
    {
        SetDeviceNotifications ( NewAudioInputDeviceID, true );
    }

    if ( ( NewAudioOutputDeviceID != NewAudioInputDeviceID ) && ( NewAudioOutputDeviceID != OldAudioInputDeviceID ) &&
         ( NewAudioOutputDeviceID != OldAudioOutputDeviceID ) )
    {
        SetDeviceNotifications ( NewAudioOutputDeviceID, true );
    }

    if ( bRegisterSystemNotifications )
    {
        AudioObjectPropertyAddress stPropertyAddress;

        stPropertyAddress.mElement = kAudioObjectPropertyElementMaster;
        stPropertyAddress.mScope   = kAudioObjectPropertyScopeGlobal;

        stPropertyAddress.mSelector = kAudioHardwarePropertyDefaultOutputDevice;

        AudioObjectAddPropertyListener ( kAudioObjectSystemObject, &stPropertyAddress, deviceNotification, this );

        stPropertyAddress.mSelector = kAudioHardwarePropertyDefaultInputDevice;

        AudioObjectAddPropertyListener ( kAudioObjectSystemObject, &stPropertyAddress, deviceNotification, this );
    }

    // a device has changed, per definition we reset the channel mapping of that
    // direction to the defaults (first two available channels)
    if ( bInDevChanged )
    {
        SetLeftInputChannel ( 0 );
        SetRightInputChannel ( 1 );
    }

    if ( bOutDevChanged )
    {
        SetLeftOutputChannel ( 0 );
        SetRightOutputChannel ( 1 );
    }
}

QString CSound::CheckInputDeviceCapabilities ( const int iInDevIdx )
{
    UInt32                      iPropertySize;
    AudioStreamBasicDescription CurDevStreamFormat;
    Float64                     inputSampleRate   = 0;
    const Float64               fSystemSampleRate = static_cast<Float64> ( SYSTEM_SAMPLE_RATE_HZ );
    AudioObjectPropertyAddress  stPropertyAddress;

    const AudioDeviceID InputDeviceID = audioInputDevice[iInDevIdx];

    stPropertyAddress.mScope   = kAudioObjectPropertyScopeGlobal;
    stPropertyAddress.mElement = kAudioObjectPropertyElementMaster;

    // check input device sample rate
    stPropertyAddress.mSelector = kAudioDevicePropertyNominalSampleRate;
    iPropertySize               = sizeof ( Float64 );

    if ( AudioObjectGetPropertyData ( InputDeviceID, &stPropertyAddress, 0, NULL, &iPropertySize, &inputSampleRate ) )
    {
        return QString ( tr ( "The audio input device is no longer available. Please check if your input device is connected correctly." ) );
    }

    if ( inputSampleRate != fSystemSampleRate )
    {
        // try to change the sample rate
        if ( AudioObjectSetPropertyData ( InputDeviceID, &stPropertyAddress, 0, NULL, sizeof ( Float64 ), &fSystemSampleRate ) != noErr )
        {
            return QString ( tr ( "The sample rate on the current input device isn't %1 Hz and is therefore incompatible. "
                                  "Please select another device or try setting the sample rate to %1 Hz "
                                  "manually via Audio-MIDI-Setup (in Applications->Utilities)." ) )
                .arg ( SYSTEM_SAMPLE_RATE_HZ );
        }
    }

    // get the stream ID of the input device (at least one stream must always exist)
    iPropertySize               = 0;
    stPropertyAddress.mSelector = kAudioDevicePropertyStreams;
    stPropertyAddress.mScope    = kAudioObjectPropertyScopeInput;

    AudioObjectGetPropertyDataSize ( InputDeviceID, &stPropertyAddress, 0, NULL, &iPropertySize );

    CVector<AudioStreamID> vInputStreamIDList ( iPropertySize );

    AudioObjectGetPropertyData ( InputDeviceID, &stPropertyAddress, 0, NULL, &iPropertySize, &vInputStreamIDList[0] );

    const AudioStreamID inputStreamID = vInputStreamIDList[0];

    // According to the AudioHardware documentation: "If the format is a linear PCM
    // format, the data will always be presented as 32 bit, native endian floating
    // point. All conversions to and from the true physical format of the hardware
    // is handled by the devices driver.".
    iPropertySize               = sizeof ( AudioStreamBasicDescription );
    stPropertyAddress.mSelector = kAudioStreamPropertyVirtualFormat;
    stPropertyAddress.mScope    = kAudioObjectPropertyScopeGlobal;

    AudioObjectGetPropertyData ( inputStreamID, &stPropertyAddress, 0, NULL, &iPropertySize, &CurDevStreamFormat );

    if ( ( CurDevStreamFormat.mFormatID != kAudioFormatLinearPCM ) || ( CurDevStreamFormat.mFramesPerPacket != 1 ) ||
         ( CurDevStreamFormat.mBitsPerChannel != 32 ) || ( !( CurDevStreamFormat.mFormatFlags & kAudioFormatFlagIsFloat ) ) ||
         ( !( CurDevStreamFormat.mFormatFlags & kAudioFormatFlagIsPacked ) ) )
    {
        return QString ( tr ( "The stream format on the current input device isn't "
                              "compatible with this software. Please select another device." ) );
    }

    // store the number of input channels for this device
    iNumInChan = CountChannels ( InputDeviceID, true );

    // clip the number of input channels to our allowed maximum
    if ( iNumInChan > MAX_NUM_IN_OUT_CHANNELS )
    {
        iNumInChan = MAX_NUM_IN_OUT_CHANNELS;
    }

    // get the channel names of the input device
    for ( int iCurInCH = 0; iCurInCH < iNumInChan; iCurInCH++ )
    {
        CFStringRef sPropertyStringValue = NULL;

        stPropertyAddress.mSelector = kAudioObjectPropertyElementName;
        stPropertyAddress.mElement  = iCurInCH + 1;
        stPropertyAddress.mScope    = kAudioObjectPropertyScopeInput;
        iPropertySize               = sizeof ( CFStringRef );

        AudioObjectGetPropertyData ( InputDeviceID, &stPropertyAddress, 0, NULL, &iPropertySize, &sPropertyStringValue );

        // convert string
        const bool bConvOK = ConvertCFStringToQString ( sPropertyStringValue, sChannelNamesInput[iCurInCH] );

        // add the "[n]:" at the beginning as is in the Audio-Midi-Setup
        if ( !bConvOK || ( iPropertySize == 0 ) )
        {
            // use a default name in case there was an error or the name is empty
            sChannelNamesInput[iCurInCH] = QString ( "%1: Channel %1" ).arg ( iCurInCH + 1 );
        }
        else
        {
            sChannelNamesInput[iCurInCH].prepend ( QString ( "%1: " ).arg ( iCurInCH + 1 ) );
        }
    }

    // special case with 4 input channels: support adding channels
    if ( iNumInChan == 4 )
    {
        // add four mixed channels (i.e. 4 normal, 4 mixed channels)
        iNumInChanPlusAddChan = 8;

        for ( int iCh = 0; iCh < iNumInChanPlusAddChan; iCh++ )
        {
            int iSelCH, iSelAddCH;

            GetSelCHAndAddCH ( iCh, iNumInChan, iSelCH, iSelAddCH );

            if ( iSelAddCH >= 0 )
            {
                // for mixed channels, show both audio channel names to be mixed
                sChannelNamesInput[iCh] = sChannelNamesInput[iSelCH] + " + " + sChannelNamesInput[iSelAddCH];
            }
        }
    }
    else
    {
        // regular case: no mixing input channels used
        iNumInChanPlusAddChan = iNumInChan;
    }

    // everything is ok, return empty string for "no error" case
    return "";
}

QString CSound::CheckOutputDeviceCapabilities ( const int iOutDevIdx )
{
    UInt32                      iPropertySize;
    AudioStreamBasicDescription CurDevStreamFormat;
    Float64                     outputSampleRate  = 0;
    const Float64               fSystemSampleRate = static_cast<Float64> ( SYSTEM_SAMPLE_RATE_HZ );
    AudioObjectPropertyAddress  stPropertyAddress;

    const AudioDeviceID OutputDeviceID = audioOutputDevice[iOutDevIdx];

    stPropertyAddress.mScope   = kAudioObjectPropertyScopeGlobal;
    stPropertyAddress.mElement = kAudioObjectPropertyElementMaster;

    // check output device sample rate
    stPropertyAddress.mSelector = kAudioDevicePropertyNominalSampleRate;
    iPropertySize               = sizeof ( Float64 );

    if ( AudioObjectGetPropertyData ( OutputDeviceID, &stPropertyAddress, 0, NULL, &iPropertySize, &outputSampleRate ) )
    {
        return QString ( tr ( "The audio output device is no longer available. Please check if your output device is connected correctly." ) );
    }

    if ( outputSampleRate != fSystemSampleRate )
    {
        // try to change the sample rate
        if ( AudioObjectSetPropertyData ( OutputDeviceID, &stPropertyAddress, 0, NULL, sizeof ( Float64 ), &fSystemSampleRate ) != noErr )
        {
            return QString ( tr ( "The sample rate on the current output device isn't %1 Hz and is therefore incompatible. "
                                  "Please select another device or try setting the sample rate to %1 Hz "
                                  "manually via Audio-MIDI-Setup (in Applications->Utilities)." ) )
                .arg ( SYSTEM_SAMPLE_RATE_HZ );
        }
    }

    // get the stream ID of the output device (at least one stream must always exist)
    iPropertySize               = 0;
    stPropertyAddress.mSelector = kAudioDevicePropertyStreams;
    stPropertyAddress.mScope    = kAudioObjectPropertyScopeOutput;

    AudioObjectGetPropertyDataSize ( OutputDeviceID, &stPropertyAddress, 0, NULL, &iPropertySize );

    CVector<AudioStreamID> vOutputStreamIDList ( iPropertySize );

    AudioObjectGetPropertyData ( OutputDeviceID, &stPropertyAddress, 0, NULL, &iPropertySize, &vOutputStreamIDList[0] );

    const AudioStreamID outputStreamID = vOutputStreamIDList[0];

    // check the stream format (see the comment in CheckInputDeviceCapabilities())
    iPropertySize               = sizeof ( AudioStreamBasicDescription );
    stPropertyAddress.mSelector = kAudioStreamPropertyVirtualFormat;
    stPropertyAddress.mScope    = kAudioObjectPropertyScopeGlobal;

    AudioObjectGetPropertyData ( outputStreamID, &stPropertyAddress, 0, NULL, &iPropertySize, &CurDevStreamFormat );

    if ( ( CurDevStreamFormat.mFormatID != kAudioFormatLinearPCM ) || ( CurDevStreamFormat.mFramesPerPacket != 1 ) ||
         ( CurDevStreamFormat.mBitsPerChannel != 32 ) || ( !( CurDevStreamFormat.mFormatFlags & kAudioFormatFlagIsFloat ) ) ||
         ( !( CurDevStreamFormat.mFormatFlags & kAudioFormatFlagIsPacked ) ) )
    {
        return QString ( tr ( "The stream format on the current output device isn't "
                              "compatible with %1. Please select another device." ) )
            .arg ( APP_NAME );
    }

    // store the number of output channels for this device
    iNumOutChan = CountChannels ( OutputDeviceID, false );

    // clip the number of output channels to our allowed maximum
    if ( iNumOutChan > MAX_NUM_IN_OUT_CHANNELS )
    {
        iNumOutChan = MAX_NUM_IN_OUT_CHANNELS;
    }

    // get the channel names of the output device
    for ( int iCurOutCH = 0; iCurOutCH < iNumOutChan; iCurOutCH++ )
    {
        CFStringRef sPropertyStringValue = NULL;

        stPropertyAddress.mSelector = kAudioObjectPropertyElementName;
        stPropertyAddress.mElement  = iCurOutCH + 1;
        stPropertyAddress.mScope    = kAudioObjectPropertyScopeOutput;
        iPropertySize               = sizeof ( CFStringRef );

        AudioObjectGetPropertyData ( OutputDeviceID, &stPropertyAddress, 0, NULL, &iPropertySize, &sPropertyStringValue );

        // convert string
        const bool bConvOK = ConvertCFStringToQString ( sPropertyStringValue, sChannelNamesOutput[iCurOutCH] );

        // add the "[n]:" at the beginning as is in the Audio-Midi-Setup
        if ( !bConvOK || ( iPropertySize == 0 ) )
        {
            // use a default name in case there was an error or the name is empty
            sChannelNamesOutput[iCurOutCH] = QString ( "%1: Channel %1" ).arg ( iCurOutCH + 1 );
        }
        else
        {
            sChannelNamesOutput[iCurOutCH].prepend ( QString ( "%1: " ).arg ( iCurOutCH + 1 ) );
        }
    }

    // everything is ok, return empty string for "no error" case
    return "";
}

void CSound::UpdateChSelection()
{
    // calculate the selected input/output buffer and the selected interleaved
    // channel index in the buffer, note that each buffer can have a different
    // number of interleaved channels
    int iChCnt;
    int iSelCHLeft, iSelAddCHLeft;
    int iSelCHRight, iSelAddCHRight;

    // initialize all buffer indexes with an invalid value
    iSelInBufferLeft     = INVALID_INDEX;
    iSelInBufferRight    = INVALID_INDEX;
    iSelAddInBufferLeft  = INVALID_INDEX; // if no additional channel used, this will stay on the invalid value
    iSelAddInBufferRight = INVALID_INDEX; // if no additional channel used, this will stay on the invalid value
    iSelOutBufferLeft    = INVALID_INDEX;
    iSelOutBufferRight   = INVALID_INDEX;

    // input
    GetSelCHAndAddCH ( iSelInputLeftChannel, iNumInChan, iSelCHLeft, iSelAddCHLeft );
    GetSelCHAndAddCH ( iSelInputRightChannel, iNumInChan, iSelCHRight, iSelAddCHRight );

    iChCnt = 0;

    for ( int iBuf = 0; iBuf < vecNumInBufChan.Size(); iBuf++ )
    {
        iChCnt += vecNumInBufChan[iBuf];

        if ( ( iSelInBufferLeft < 0 ) && ( iChCnt > iSelCHLeft ) )
        {
            iSelInBufferLeft   = iBuf;
            iSelInInterlChLeft = iSelCHLeft - iChCnt + vecNumInBufChan[iBuf];
        }

        if ( ( iSelInBufferRight < 0 ) && ( iChCnt > iSelCHRight ) )
        {
            iSelInBufferRight   = iBuf;
            iSelInInterlChRight = iSelCHRight - iChCnt + vecNumInBufChan[iBuf];
        }

        if ( ( iSelAddCHLeft >= 0 ) && ( iSelAddInBufferLeft < 0 ) && ( iChCnt > iSelAddCHLeft ) )
        {
            iSelAddInBufferLeft   = iBuf;
            iSelAddInInterlChLeft = iSelAddCHLeft - iChCnt + vecNumInBufChan[iBuf];
        }

        if ( ( iSelAddCHRight >= 0 ) && ( iSelAddInBufferRight < 0 ) && ( iChCnt > iSelAddCHRight ) )
        {
            iSelAddInBufferRight   = iBuf;
            iSelAddInInterlChRight = iSelAddCHRight - iChCnt + vecNumInBufChan[iBuf];
        }
    }

    // output
    GetSelCHAndAddCH ( iSelOutputLeftChannel, iNumOutChan, iSelCHLeft, iSelAddCHLeft );
    GetSelCHAndAddCH ( iSelOutputRightChannel, iNumOutChan, iSelCHRight, iSelAddCHRight );

    iChCnt = 0;

    for ( int iBuf = 0; iBuf < vecNumOutBufChan.Size(); iBuf++ )
    {
        iChCnt += vecNumOutBufChan[iBuf];

        if ( ( iSelOutBufferLeft < 0 ) && ( iChCnt > iSelCHLeft ) )
        {
            iSelOutBufferLeft   = iBuf;
            iSelOutInterlChLeft = iSelCHLeft - iChCnt + vecNumOutBufChan[iBuf];
        }

        if ( ( iSelOutBufferRight < 0 ) && ( iChCnt > iSelCHRight ) )
        {
            iSelOutBufferRight   = iBuf;
            iSelOutInterlChRight = iSelCHRight - iChCnt + vecNumOutBufChan[iBuf];
        }
    }
}

void CSound::SetLeftInputChannel ( const int iNewChan )
{
    // apply parameter after input parameter check
    if ( ( iNewChan >= 0 ) && ( iNewChan < iNumInChanPlusAddChan ) )
    {
        iSelInputLeftChannel = iNewChan;
        UpdateChSelection();
    }
}

void CSound::SetRightInputChannel ( const int iNewChan )
{
    // apply parameter after input parameter check
    if ( ( iNewChan >= 0 ) && ( iNewChan < iNumInChanPlusAddChan ) )
    {
        iSelInputRightChannel = iNewChan;
        UpdateChSelection();
    }
}

void CSound::SetLeftOutputChannel ( const int iNewChan )
{
    // apply parameter after input parameter check
    if ( ( iNewChan >= 0 ) && ( iNewChan < iNumOutChan ) )
    {
        iSelOutputLeftChannel = iNewChan;
        UpdateChSelection();
    }
}

void CSound::SetRightOutputChannel ( const int iNewChan )
{
    // apply parameter after input parameter check
    if ( ( iNewChan >= 0 ) && ( iNewChan < iNumOutChan ) )
    {
        iSelOutputRightChannel = iNewChan;
        UpdateChSelection();
    }
}

void CSound::Start()
{
    // register the callback function for input and output
    AudioDeviceCreateIOProcID ( CurrentAudioInputDeviceID, callbackIO, this, &audioInputProcID );

    AudioDeviceCreateIOProcID ( CurrentAudioOutputDeviceID, callbackIO, this, &audioOutputProcID );

    // start the audio stream
    AudioDeviceStart ( CurrentAudioInputDeviceID, audioInputProcID );
    AudioDeviceStart ( CurrentAudioOutputDeviceID, audioOutputProcID );

    // call base class
    CSoundBase::Start();
}

void CSound::Stop()
{
    // stop the audio stream
    AudioDeviceStop ( CurrentAudioInputDeviceID, audioInputProcID );
    AudioDeviceStop ( CurrentAudioOutputDeviceID, audioOutputProcID );

    // unregister the callback function for input and output
    AudioDeviceDestroyIOProcID ( CurrentAudioInputDeviceID, audioInputProcID );
    AudioDeviceDestroyIOProcID ( CurrentAudioOutputDeviceID, audioOutputProcID );

    // call base class
    CSoundBase::Stop();
}

void CSound::EnableMIDI ( bool bEnable )
{
    if ( bEnable )
    {
        // Create MIDI port if no port exists
        if ( midiInPortRef == static_cast<MIDIPortRef> ( NULL ) )
        {
            CreateMIDIPort();
        }
    }
    else
    {
        // Destroy MIDI port if it exists
        if ( midiInPortRef != static_cast<MIDIPortRef> ( NULL ) )
        {
            DestroyMIDIPort();
        }
    }
}

bool CSound::IsMIDIEnabled() const { return ( midiInPortRef != static_cast<MIDIPortRef> ( NULL ) ); }

QStringList CSound::GetMIDIDevNames()
{
    QStringList deviceNamesList;

    // Get all available MIDI sources
    const int iNMIDISources = MIDIGetNumberOfSources();

    for ( int i = 0; i < iNMIDISources; i++ )
    {
        MIDIEndpointRef src = MIDIGetSource ( i );
        CFStringRef     deviceName;

        // Get the name of the MIDI source
        OSStatus result = MIDIObjectGetStringProperty ( src, kMIDIPropertyDisplayName, &deviceName );
        if ( result == noErr && deviceName != nullptr )
        {
            QString name = QString::fromCFString ( deviceName );
            deviceNamesList.append ( name );
            CFRelease ( deviceName );
        }
        else
        {
            // Fallback to generic name if display name not available
            deviceNamesList.append ( QString ( "MIDI Source %1" ).arg ( i ) );
        }
    }

    return deviceNamesList;
}

void CSound::CreateMIDIPort()
{
    if ( midiClient == static_cast<MIDIClientRef> ( NULL ) )
    {
        // Create MIDI client
        OSStatus result = MIDIClientCreate ( CFSTR ( APP_NAME ), NULL, NULL, &midiClient );
        if ( result != noErr )
        {
            qWarning() << "Failed to create CoreAudio MIDI client. Error code:" << result;
            return;
        }
    }

    if ( midiInPortRef == static_cast<MIDIPortRef> ( NULL ) )
    {
        // Create MIDI input port
        OSStatus result = MIDIInputPortCreate ( midiClient, CFSTR ( "Input port" ), callbackMIDI, this, &midiInPortRef );
        if ( result != noErr )
        {
            qWarning() << "Failed to create CoreAudio MIDI input port. Error code:" << result;
            return;
        }

        // Log available MIDI devices
        const int iNMIDISources = MIDIGetNumberOfSources();
        qInfo() << qUtf8Printable ( QString ( "- MIDI devices found: %1" ).arg ( iNMIDISources ) );

        // Connect to selected MIDI device if one is specified
        if ( !strMIDIDevice.isEmpty() )
        {
            // Find the MIDI source by name
            for ( int i = 0; i < iNMIDISources; i++ )
            {
                MIDIEndpointRef src = MIDIGetSource ( i );
                CFStringRef     deviceName;

                OSStatus nameResult = MIDIObjectGetStringProperty ( src, kMIDIPropertyDisplayName, &deviceName );
                if ( nameResult == noErr && deviceName != nullptr )
                {
                    QString name = QString::fromCFString ( deviceName );
                    CFRelease ( deviceName );

                    if ( name == strMIDIDevice )
                    {
                        qInfo() << qUtf8Printable ( QString ( "  %1: %2" ).arg ( i ).arg ( name ) );

                        // Connect to this source
                        result = MIDIPortConnectSource ( midiInPortRef, src, nullptr );
                        if ( result != noErr )
                        {
                            qWarning() << "Failed to connect to MIDI source" << strMIDIDevice << ". Error code:" << result;
                        }
                    }
                    else
                    {
                        qInfo() << qUtf8Printable ( QString ( "  %1: %2 (ignored)" ).arg ( i ).arg ( name ) );
                    }
                }
                else
                {
                    // Fallback to generic name if display name not available
                    QString fallbackName = QString ( "MIDI Source %1" ).arg ( i );
                    qInfo() << qUtf8Printable ( QString ( "  %1: %2 (ignored)" ).arg ( i ).arg ( fallbackName ) );
                }
            }
        }
        else
        {
            // No specific device selected, list all available devices
            for ( int i = 0; i < iNMIDISources; i++ )
            {
                MIDIEndpointRef src = MIDIGetSource ( i );
                CFStringRef     deviceName;

                OSStatus nameResult = MIDIObjectGetStringProperty ( src, kMIDIPropertyDisplayName, &deviceName );
                if ( nameResult == noErr && deviceName != nullptr )
                {
                    QString name = QString::fromCFString ( deviceName );
                    qInfo() << qUtf8Printable ( QString ( "  %1: %2" ).arg ( i ).arg ( name ) );
                    CFRelease ( deviceName );
                }
                else
                {
                    // Fallback to generic name if display name not available
                    qInfo() << qUtf8Printable ( QString ( "  %1: MIDI Source %1" ).arg ( i ) );
                }
            }
        }
    }
}

void CSound::DestroyMIDIPort()
{
    if ( midiInPortRef != static_cast<MIDIPortRef> ( NULL ) )
    {
        // Dispose of the MIDI input port (connections are automatically cleaned up)
        OSStatus result = MIDIPortDispose ( midiInPortRef );
        if ( result != noErr )
        {
            qWarning() << "Failed to dispose CoreAudio MIDI input port. Error code:" << result;
        }
        midiInPortRef = static_cast<MIDIPortRef> ( NULL );

        qInfo() << "CoreAudio MIDI port destroyed";
    }
}

int CSound::Init ( const int iNewPrefMonoBufferSize )
{
    UInt32 iActualMonoBufferSize;

    // Error message string: in case buffer sizes on input and output cannot be
    // set to the same value
    const QString strErrBufSize = tr ( "The buffer sizes of the current "
                                       "input and output audio device can't be set to a common value. Please "
                                       "select different input/output devices in your system settings." );

    // try to set input buffer size
    iActualMonoBufferSize = SetBufferSize ( CurrentAudioInputDeviceID, true, iNewPrefMonoBufferSize );

    if ( iActualMonoBufferSize != static_cast<UInt32> ( iNewPrefMonoBufferSize ) )
    {
        // try to set the input buffer size to the output so that we
        // have a matching pair
        if ( SetBufferSize ( CurrentAudioOutputDeviceID, false, iActualMonoBufferSize ) != iActualMonoBufferSize )
        {
            throw CGenErr ( strErrBufSize );
        }
    }
    else
    {
        // try to set output buffer size
        if ( SetBufferSize ( CurrentAudioOutputDeviceID, false, iNewPrefMonoBufferSize ) != static_cast<UInt32> ( iNewPrefMonoBufferSize ) )
        {
            throw CGenErr ( strErrBufSize );
        }
    }

    // store buffer size
    iCoreAudioBufferSizeMono = iActualMonoBufferSize;

    // init base class
    CSoundBase::Init ( iCoreAudioBufferSizeMono );

    // set internal buffer size value and calculate stereo buffer size
    iCoreAudioBufferSizeStereo = 2 * iCoreAudioBufferSizeMono;

    // create memory for intermediate audio buffer
    vecsTmpAudioSndCrdStereo.Init ( iCoreAudioBufferSizeStereo );

    return iCoreAudioBufferSizeMono;
}

UInt32 CSound::SetBufferSize ( AudioDeviceID& audioDeviceID, const bool bIsInput, UInt32 iPrefBufferSize )
{
    AudioObjectPropertyAddress stPropertyAddress;
    stPropertyAddress.mSelector = kAudioDevicePropertyBufferFrameSize;

    if ( bIsInput )
    {
        stPropertyAddress.mScope = kAudioDevicePropertyScopeInput;
    }
    else
    {
        stPropertyAddress.mScope = kAudioDevicePropertyScopeOutput;
    }

    stPropertyAddress.mElement = kAudioObjectPropertyElementMaster;

    // first set the value
    UInt32 iSizeBufValue = sizeof ( UInt32 );

    AudioObjectSetPropertyData ( audioDeviceID, &stPropertyAddress, 0, NULL, iSizeBufValue, &iPrefBufferSize );

    // read back which value is actually used
    UInt32 iActualMonoBufferSize = 0;

    AudioObjectGetPropertyData ( audioDeviceID, &stPropertyAddress, 0, NULL, &iSizeBufValue, &iActualMonoBufferSize );

    return iActualMonoBufferSize;
}

OSStatus CSound::deviceNotification ( AudioDeviceID, UInt32, const AudioObjectPropertyAddress* inAddresses, void* inRefCon )
{
    CSound* pSound = static_cast<CSound*> ( inRefCon );

    if ( ( inAddresses->mSelector == kAudioDevicePropertyDeviceHasChanged ) || ( inAddresses->mSelector == kAudioDevicePropertyDeviceIsAlive ) ||
         ( inAddresses->mSelector == kAudioHardwarePropertyDefaultOutputDevice ) ||
         ( inAddresses->mSelector == kAudioHardwarePropertyDefaultInputDevice ) )
    {
        if ( ( inAddresses->mSelector == kAudioDevicePropertyDeviceHasChanged ) || ( inAddresses->mSelector == kAudioDevicePropertyDeviceIsAlive ) )
        {
            // if any property of the device has changed, do a full reload
            pSound->EmitReinitRequestSignal ( RS_RELOAD_RESTART_AND_INIT );
        }
        else
        {
            // for any other change in audio devices, just initiate a restart which
            // triggers an update of the sound device selection combo box
            pSound->EmitReinitRequestSignal ( RS_ONLY_RESTART );
        }
    }

    return noErr;
}

OSStatus CSound::callbackIO ( AudioDeviceID inDevice,
                              const AudioTimeStamp*,
                              const AudioBufferList* inInputData,
                              const AudioTimeStamp*,
                              AudioBufferList* outOutputData,
                              const AudioTimeStamp*,
                              void* inRefCon )
{
    CSound* pSound = static_cast<CSound*> ( inRefCon );

    // both, the input and output device use the same callback function
    QMutexLocker locker ( &pSound->MutexAudioProcessCallback );

    const int           iCoreAudioBufferSizeMono = pSound->iCoreAudioBufferSizeMono;
    const int           iSelInBufferLeft         = pSound->iSelInBufferLeft;
    const int           iSelInBufferRight        = pSound->iSelInBufferRight;
    const int           iSelInInterlChLeft       = pSound->iSelInInterlChLeft;
    const int           iSelInInterlChRight      = pSound->iSelInInterlChRight;
    const int           iSelAddInBufferLeft      = pSound->iSelAddInBufferLeft;
    const int           iSelAddInBufferRight     = pSound->iSelAddInBufferRight;
    const int           iSelAddInInterlChLeft    = pSound->iSelAddInInterlChLeft;
    const int           iSelAddInInterlChRight   = pSound->iSelAddInInterlChRight;
    const int           iSelOutBufferLeft        = pSound->iSelOutBufferLeft;
    const int           iSelOutBufferRight       = pSound->iSelOutBufferRight;
    const int           iSelOutInterlChLeft      = pSound->iSelOutInterlChLeft;
    const int           iSelOutInterlChRight     = pSound->iSelOutInterlChRight;
    const CVector<int>& vecNumInBufChan          = pSound->vecNumInBufChan;
    const CVector<int>& vecNumOutBufChan         = pSound->vecNumOutBufChan;

    if ( ( inDevice == pSound->CurrentAudioInputDeviceID ) && inInputData && pSound->bRun )
    {
        // check sizes (note that float32 has four bytes)
        if ( ( iSelInBufferLeft >= 0 ) && ( iSelInBufferLeft < static_cast<int> ( inInputData->mNumberBuffers ) ) && ( iSelInBufferRight >= 0 ) &&
             ( iSelInBufferRight < static_cast<int> ( inInputData->mNumberBuffers ) ) &&
             ( iSelAddInBufferLeft < static_cast<int> ( inInputData->mNumberBuffers ) ) &&
             ( iSelAddInBufferRight < static_cast<int> ( inInputData->mNumberBuffers ) ) &&
             ( inInputData->mBuffers[iSelInBufferLeft].mDataByteSize ==
               static_cast<UInt32> ( vecNumInBufChan[iSelInBufferLeft] * iCoreAudioBufferSizeMono * 4 ) ) &&
             ( inInputData->mBuffers[iSelInBufferRight].mDataByteSize ==
               static_cast<UInt32> ( vecNumInBufChan[iSelInBufferRight] * iCoreAudioBufferSizeMono * 4 ) ) )
        {
            Float32* pLeftData             = static_cast<Float32*> ( inInputData->mBuffers[iSelInBufferLeft].mData );
            Float32* pRightData            = static_cast<Float32*> ( inInputData->mBuffers[iSelInBufferRight].mData );
            int      iNumChanPerFrameLeft  = vecNumInBufChan[iSelInBufferLeft];
            int      iNumChanPerFrameRight = vecNumInBufChan[iSelInBufferRight];

            // copy input data
            for ( int i = 0; i < iCoreAudioBufferSizeMono; i++ )
            {
                // copy left and right channels separately
                pSound->vecsTmpAudioSndCrdStereo[2 * i]     = Float2Short ( pLeftData[iNumChanPerFrameLeft * i + iSelInInterlChLeft] * _MAXSHORT );
                pSound->vecsTmpAudioSndCrdStereo[2 * i + 1] = Float2Short ( pRightData[iNumChanPerFrameRight * i + iSelInInterlChRight] * _MAXSHORT );
            }

            // add an additional optional channel
            if ( iSelAddInBufferLeft >= 0 )
            {
                pLeftData            = static_cast<Float32*> ( inInputData->mBuffers[iSelAddInBufferLeft].mData );
                iNumChanPerFrameLeft = vecNumInBufChan[iSelAddInBufferLeft];

                for ( int i = 0; i < iCoreAudioBufferSizeMono; i++ )
                {
                    pSound->vecsTmpAudioSndCrdStereo[2 * i] = Float2Short ( pSound->vecsTmpAudioSndCrdStereo[2 * i] +
                                                                            pLeftData[iNumChanPerFrameLeft * i + iSelAddInInterlChLeft] * _MAXSHORT );
                }
            }

            if ( iSelAddInBufferRight >= 0 )
            {
                pRightData            = static_cast<Float32*> ( inInputData->mBuffers[iSelAddInBufferRight].mData );
                iNumChanPerFrameRight = vecNumInBufChan[iSelAddInBufferRight];

                for ( int i = 0; i < iCoreAudioBufferSizeMono; i++ )
                {
                    pSound->vecsTmpAudioSndCrdStereo[2 * i + 1] = Float2Short (
                        pSound->vecsTmpAudioSndCrdStereo[2 * i + 1] + pRightData[iNumChanPerFrameRight * i + iSelAddInInterlChRight] * _MAXSHORT );
                }
            }
        }
        else
        {
            // incompatible sizes, clear work buffer
            pSound->vecsTmpAudioSndCrdStereo.Reset ( 0 );
        }

        // call processing callback function
        pSound->ProcessCallback ( pSound->vecsTmpAudioSndCrdStereo );
    }

    if ( ( inDevice == pSound->CurrentAudioOutputDeviceID ) && outOutputData && pSound->bRun )
    {
        // check sizes (note that float32 has four bytes)
        if ( ( iSelOutBufferLeft >= 0 ) && ( iSelOutBufferLeft < static_cast<int> ( outOutputData->mNumberBuffers ) ) &&
             ( iSelOutBufferRight >= 0 ) && ( iSelOutBufferRight < static_cast<int> ( outOutputData->mNumberBuffers ) ) &&
             ( outOutputData->mBuffers[iSelOutBufferLeft].mDataByteSize ==
               static_cast<UInt32> ( vecNumOutBufChan[iSelOutBufferLeft] * iCoreAudioBufferSizeMono * 4 ) ) &&
             ( outOutputData->mBuffers[iSelOutBufferRight].mDataByteSize ==
               static_cast<UInt32> ( vecNumOutBufChan[iSelOutBufferRight] * iCoreAudioBufferSizeMono * 4 ) ) )
        {
            Float32* pLeftData             = static_cast<Float32*> ( outOutputData->mBuffers[iSelOutBufferLeft].mData );
            Float32* pRightData            = static_cast<Float32*> ( outOutputData->mBuffers[iSelOutBufferRight].mData );
            int      iNumChanPerFrameLeft  = vecNumOutBufChan[iSelOutBufferLeft];
            int      iNumChanPerFrameRight = vecNumOutBufChan[iSelOutBufferRight];

            // copy output data
            for ( int i = 0; i < iCoreAudioBufferSizeMono; i++ )
            {
                // copy left and right channels separately
                pLeftData[iNumChanPerFrameLeft * i + iSelOutInterlChLeft]    = (Float32) pSound->vecsTmpAudioSndCrdStereo[2 * i] / _MAXSHORT;
                pRightData[iNumChanPerFrameRight * i + iSelOutInterlChRight] = (Float32) pSound->vecsTmpAudioSndCrdStereo[2 * i + 1] / _MAXSHORT;
            }
        }
    }

    return kAudioHardwareNoError;
}

void CSound::callbackMIDI ( const MIDIPacketList* pktlist, void* refCon, void* )
{
    CSound* pSound = static_cast<CSound*> ( refCon );

    if ( pSound->midiInPortRef != static_cast<MIDIPortRef> ( NULL ) )
    {
        MIDIPacket* midiPacket = const_cast<MIDIPacket*> ( pktlist->packet );

        for ( unsigned int j = 0; j < pktlist->numPackets; j++ )
        {
            // copy packet and send it to the MIDI parser
            CVector<uint8_t> vMIDIPaketBytes ( midiPacket->length );
            for ( int i = 0; i < midiPacket->length; i++ )
            {
                vMIDIPaketBytes[i] = static_cast<uint8_t> ( midiPacket->data[i] );
            }
            pSound->ParseMIDIMessage ( vMIDIPaketBytes );

            midiPacket = MIDIPacketNext ( midiPacket );
        }
    }
}

bool CSound::ConvertCFStringToQString ( const CFStringRef stringRef, QString& sOut )
{
    // check if the string reference is a valid pointer
    if ( stringRef != NULL )
    {
        // first check if the string is not empty
        if ( CFStringGetLength ( stringRef ) > 0 )
        {
            // convert CFString in c-string (quick hack!) and then in QString
            char* sC_strPropValue = (char*) malloc ( CFStringGetLength ( stringRef ) * 3 + 1 );

            if ( CFStringGetCString ( stringRef, sC_strPropValue, CFStringGetLength ( stringRef ) * 3 + 1, kCFStringEncodingUTF8 ) )
            {
                sOut = sC_strPropValue;
                free ( sC_strPropValue );

                return true; // OK
            }
        }

        // release the string reference because it is not needed anymore
        CFRelease ( stringRef );
    }

    return false; // not OK
}

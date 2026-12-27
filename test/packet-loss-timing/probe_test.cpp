// Copyright (c) 2026
// Author(s): The Jamulus Development Team
// Licensed under AGPL 3.0 or any later version. See COPYING for details.

#include "probe.h"

#include <cassert>
#include <string>

#ifdef PACKET_LOSS_TIMING
#    include <thread>
#    include <vector>
#    include <fstream>
#endif

int main ( int argc, char** argv )
{
    assert ( argc >= 2 );
    const std::string action = argv[1];
#ifdef PACKET_LOSS_TIMING
    using namespace PacketLossTiming;
    if ( action == "api" )
    {
        assert ( argc == 3 );
        const std::string path = argv[2];
        Recorder          disabled ( Mode::Disabled );
        Token             empty = disabled.begin ( Endpoint::Client, Probe::Callback );
        disabled.end ( empty );
        assert ( empty.start_ns == 0 && disabled.stats().seen[0] == 0 && disabled.finish() );

        Recorder probeOnly ( Mode::ProbeOnly );
        Token    timed = probeOnly.begin ( Endpoint::Client, Probe::Callback );
        probeOnly.end ( timed );
        assert ( timed.start_ns > 0 && probeOnly.stats().seen[0] == 0 && probeOnly.finish() );

        {
            Recorder recorder ( Mode::Record, path, 4 );
            Context  context;
            context.channel       = 7;
            context.frame_samples = 64;
            context.thread_mode   = 1;
            context.clients       = 2;
            context.thread        = 3;
            context.deadline_ns   = 1;
            Token first           = recorder.begin ( Endpoint::Client, Probe::Callback, context );
            recorder.end ( first, 0, Codec::Raw );
            Token second = recorder.begin ( Endpoint::Client, Probe::Callback, context );
            recorder.end ( second, 1, Codec::Raw );
            assert ( first.interval_ns == 0 && second.interval_ns > 0 );
            Token separate = recorder.begin ( Endpoint::Server, Probe::Callback, context );
            recorder.end ( separate );
            assert ( separate.interval_ns == 0 );
            Token get = recorder.begin ( Endpoint::Server, Probe::GetData, context );
            recorder.end ( get, 2 );
            assert ( get.interval_ns == 0 );
            Token jack = recorder.begin ( Endpoint::Client, Probe::JackCallback, context );
            recorder.end ( jack );
            Token raw = recorder.begin ( Endpoint::Client, Probe::ReceiveRaw, context );
            recorder.end ( raw, 3, Codec::Raw );
            recorder.driverError();
            Stats overflow = recorder.stats();
            assert ( !overflow.complete && overflow.dropped == 2 && overflow.dropped_callbacks == 1 );
            assert ( overflow.driver_errors == 1 );
            assert ( overflow.seen[0] == 3 && overflow.retained[0] == 3 && overflow.overruns >= 1 && overflow.interval_overruns >= 1 );
            recorder.drain();
            assert ( !recorder.stats().complete );
            Token wrapped = recorder.begin ( Endpoint::Server, Probe::ReceiveRaw, context );
            recorder.end ( wrapped, 0, Codec::Raw );
            assert ( !recorder.finish() );
            assert ( recorder.stats().retained[3] == 1 );
            assert ( !recorder.finish() );
        }
        {
            Recorder                 recorder ( Mode::Record, path + "-concurrent", 4096 );
            std::vector<std::thread> threads;
            for ( int i = 0; i < 4; ++i )
            {
                threads.emplace_back ( [&recorder, i] {
                    Context context;
                    context.channel = i;
                    for ( int frame = 0; frame < 1000; ++frame )
                    {
                        Token token = recorder.begin ( Endpoint::Server, Probe::GetData, context );
                        recorder.end ( token, 0, Codec::Raw );
                    }
                } );
            }
            for ( auto& thread : threads )
            {
                thread.join();
            }
            recorder.drain();
            assert ( recorder.stats().complete && recorder.stats().seen[2] == 4000 && recorder.stats().retained[2] == 4000 );
            assert ( recorder.finish() );
        }
    }
    else if ( action == "environment" )
    {
        for ( int i = 0; i < 20; ++i )
        {
            Token token = begin ( Endpoint::Calibration, Probe::Callback );
            end ( token );
        }
        std::this_thread::sleep_for ( std::chrono::milliseconds ( 100 ) );
        finish();
    }
    else if ( action == "status-failure" )
    {
        assert ( argc == 3 );
        Recorder recorder ( Mode::Record, argv[2] );
        Token    token = recorder.begin ( Endpoint::Client, Probe::Callback );
        recorder.end ( token );
        assert ( !recorder.finish() );
        assert ( !recorder.stats().complete );
        assert ( !recorder.finish() );
    }
    else if ( action == "benchmark" )
    {
        assert ( argc == 5 );
        const int             iterations = std::stoi ( argv[2] );
        const std::string     mode       = argv[3];
        const std::string     path       = argv[4];
        const Mode            selected   = mode == "disabled" ? Mode::Disabled : mode == "probe-only" ? Mode::ProbeOnly : Mode::Record;
        Recorder              recorder ( selected, selected == Mode::Record ? path + ".timing.jsonl" : "", 262144 );
        std::vector<uint64_t> cycles ( iterations );
        std::vector<uint64_t> drains;
        for ( int i = 0; i < iterations; ++i )
        {
            const auto start = std::chrono::steady_clock::now();
            for ( Probe probe : { Probe::JackCallback, Probe::Callback, Probe::GetData, Probe::ReceiveRaw } )
            {
                Token token = recorder.begin ( Endpoint::Calibration, probe, context ( 64 ) );
                recorder.end ( token, 0, Codec::Raw );
            }
            cycles[i] =
                static_cast<uint64_t> ( std::chrono::duration_cast<std::chrono::nanoseconds> ( std::chrono::steady_clock::now() - start ).count() );
            if ( ( i + 1 ) % 256 == 0 )
            {
                const auto drain = std::chrono::steady_clock::now();
                recorder.drain();
                drains.push_back ( static_cast<uint64_t> (
                    std::chrono::duration_cast<std::chrono::nanoseconds> ( std::chrono::steady_clock::now() - drain ).count() ) );
            }
        }
        const auto finish = std::chrono::steady_clock::now();
        recorder.finish();
        const auto    final = std::chrono::duration_cast<std::chrono::nanoseconds> ( std::chrono::steady_clock::now() - finish ).count();
        std::ofstream output ( path );
        output << "{\"mode\":\"" << mode << "\",\"iterations\":" << iterations << ",\"cycles\":[";
        for ( size_t i = 0; i < cycles.size(); ++i )
        {
            output << ( i ? "," : "" ) << cycles[i];
        }
        output << "],\"drains\":[";
        for ( size_t i = 0; i < drains.size(); ++i )
        {
            output << ( i ? "," : "" ) << drains[i];
        }
        output << "],\"finish_ns\":" << final << "}\n";
    }
    else
    {
        assert ( false );
    }
#else
    (void) argc;
    assert ( action == "disabled" );
    const PacketLossTiming::Token token = PacketLossTiming::begin ( PacketLossTiming::Endpoint::Client, PacketLossTiming::Probe::Callback );
    PacketLossTiming::end ( token );
    PacketLossTiming::finish();
#endif
    return 0;
}

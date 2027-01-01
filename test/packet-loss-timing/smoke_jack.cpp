/*
 * Copyright (c) 2026
 * Author(s): The Jamulus Development Team
 * Licensed under AGPL 3.0 or any later version. See COPYING for details.
 */

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <csignal>
#include <cstring>
#include <jack/jack.h>
#include <string>
#include <thread>

namespace
{
constexpr double           PI        = 3.14159265358979323846;
constexpr unsigned int     POSITIONS = 8;
volatile std::sig_atomic_t stopped   = 0;

void Stop ( int ) { stopped = 1; }

struct Ports
{
    struct Frame
    {
        unsigned int frame;
        long long    time;
        double       peak[2];
        unsigned int positions[POSITIONS];
        float        samples[2][POSITIONS];
    };

    jack_port_t*                    out[2];
    jack_port_t*                    in[2];
    unsigned int                    phase   = 0;
    bool                            capture = false;
    std::atomic<unsigned int>       frames{ 0 };
    std::atomic<unsigned int>       size{ 0 };
    std::atomic<unsigned int>       samples{ 0 };
    std::atomic<unsigned int>       peak[2];
    std::atomic<unsigned long long> squares[2];
    std::array<Frame, 4096>         history;
    std::atomic<unsigned int>       read{ 0 };
    std::atomic<bool>               overflow{ false };
};

int Process ( jack_nframes_t frames, void* arg )
{
    Ports& ports = *static_cast<Ports*> ( arg );
    ports.size.store ( frames );
    const unsigned int index = ports.frames.load ( std::memory_order_relaxed );
    Ports::Frame       frame{};
    frame.frame = index;
    if ( ports.capture )
    {
        frame.time = std::chrono::duration_cast<std::chrono::nanoseconds> ( std::chrono::steady_clock::now().time_since_epoch() ).count();
        const unsigned int last = frames ? frames - 1 : 0;
        frame.positions[0]      = 0;
        frame.positions[1]      = std::min ( 1u, last );
        frame.positions[2]      = std::min ( 2u, last );
        frame.positions[3]      = std::min ( 15u, last );
        frame.positions[4]      = std::min ( 16u, last );
        frame.positions[5]      = std::min ( 32u, last );
        frame.positions[6]      = last > 0 ? last - 1 : 0;
        frame.positions[7]      = last;
    }
    for ( unsigned int channel = 0; channel < 2; channel++ )
    {
        auto*        out       = static_cast<float*> ( jack_port_get_buffer ( ports.out[channel], frames ) );
        auto*        in        = static_cast<float*> ( jack_port_get_buffer ( ports.in[channel], frames ) );
        const double frequency = channel == 0 ? 440.0 : 660.0;
        const double amplitude = channel == 0 ? 0.25 : 0.20;
        double       square    = 0;
        unsigned int peak      = 0;
        for ( jack_nframes_t i = 0; i < frames; i++ )
        {
            out[i]            = static_cast<float> ( amplitude * std::sin ( 2 * PI * frequency * ( ports.phase + i ) / 48000 ) );
            const float value = std::fabs ( in[i] );
            if ( value < 1.0f )
            {
                square += value * value;
                peak = std::max ( peak, static_cast<unsigned int> ( value * 1000000 ) );
            }
        }
        frame.peak[channel] = peak / 1000000.0;
        if ( ports.capture )
        {
            for ( unsigned int i = 0; i < POSITIONS; i++ )
            {
                frame.samples[channel][i] = frames ? in[frame.positions[i]] : 0;
            }
        }
        ports.squares[channel].fetch_add ( static_cast<unsigned long long> ( square * 1000000000 ) );
        unsigned int old = ports.peak[channel].load();
        while ( old < peak && !ports.peak[channel].compare_exchange_weak ( old, peak ) )
        {}
    }
    if ( ports.capture )
    {
        const unsigned int history = index % ports.history.size();
        if ( index - ports.read.load ( std::memory_order_acquire ) >= ports.history.size() )
        {
            ports.overflow.store ( true );
        }
        else
        {
            ports.history[history] = frame;
        }
    }
    ports.phase += frames;
    ports.samples.fetch_add ( frames );
    ports.frames.store ( index + 1, std::memory_order_release );
    return 0;
}

int Connect ( jack_client_t* client, Ports& ports, const std::string& target )
{
    const char* names[] = { "input left", "input right", "output left", "output right" };
    for ( unsigned int i = 0; i < 2; i++ )
    {
        const std::string input  = target + ":" + names[i];
        const std::string output = target + ":" + names[i + 2];
        if ( !jack_port_by_name ( client, input.c_str() ) || !jack_port_by_name ( client, output.c_str() ) )
        {
            return 1;
        }
        if ( !jack_port_connected_to ( ports.out[i], input.c_str() ) && jack_connect ( client, jack_port_name ( ports.out[i] ), input.c_str() ) != 0 )
        {
            return 1;
        }
        if ( !jack_port_connected_to ( ports.in[i], output.c_str() ) && jack_connect ( client, output.c_str(), jack_port_name ( ports.in[i] ) ) != 0 )
        {
            return 1;
        }
    }
    return 0;
}
} // namespace

int main ( int argc, char** argv )
{
    if ( argc < 2 || argc > 5 )
    {
        std::fprintf ( stderr, "usage: smoke_jack <Jamulus JACK client name> [--frames] [--name <JACK name>]\n" );
        return 1;
    }
    Ports       ports;
    const char* name = "packet-loss-smoke";
    for ( int i = 2; i < argc; i++ )
    {
        if ( std::strcmp ( argv[i], "--frames" ) == 0 )
        {
            ports.capture = true;
        }
        else if ( std::strcmp ( argv[i], "--name" ) == 0 && i + 1 < argc )
        {
            name = argv[++i];
        }
        else
        {
            std::fprintf ( stderr, "unknown JACK helper option: %s\n", argv[i] );
            return 1;
        }
    }
    jack_status_t  status;
    jack_client_t* client = jack_client_open ( name, JackNullOption, &status );
    if ( client == nullptr )
    {
        std::fprintf ( stderr, "could not open JACK client\n" );
        return 1;
    }
    const char* out[] = { "output left", "output right" };
    const char* in[]  = { "input left", "input right" };
    for ( unsigned int i = 0; i < 2; i++ )
    {
        ports.out[i] = jack_port_register ( client, out[i], JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0 );
        ports.in[i]  = jack_port_register ( client, in[i], JACK_DEFAULT_AUDIO_TYPE, JackPortIsInput, 0 );
        ports.peak[i].store ( 0 );
        ports.squares[i].store ( 0 );
    }
    jack_set_process_callback ( client, Process, &ports );
    if ( jack_activate ( client ) != 0 )
    {
        std::fprintf ( stderr, "could not activate JACK client\n" );
        jack_client_close ( client );
        return 1;
    }
    const auto rate = jack_get_sample_rate ( client );
    std::printf ( "rate %u\n", rate );
    std::fflush ( stdout );
    if ( rate != 48000 )
    {
        jack_client_close ( client );
        return 1;
    }
    bool               connected          = false;
    unsigned int       previousSamples    = 0;
    unsigned long long previousSquares[2] = { 0, 0 };
    unsigned int       previousFrame      = 0;
    std::signal ( SIGTERM, Stop );
    std::signal ( SIGINT, Stop );
    while ( !stopped )
    {
        if ( !connected && Connect ( client, ports, argv[1] ) == 0 )
        {
            connected = true;
            std::printf ( "connected\n" );
        }
        const unsigned int samples = ports.samples.load();
        const unsigned int frames  = ports.frames.load ( std::memory_order_acquire );
        if ( ports.capture )
        {
            while ( previousFrame < frames )
            {
                const auto& frame = ports.history[previousFrame % ports.history.size()];
                std::printf ( "frame index=%u time_ns=%lld left_peak=%.6f right_peak=%.6f positions=%u,%u,%u,%u,%u,%u,%u,%u "
                              "left_samples=%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f right_samples=%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f\n",
                              frame.frame,
                              frame.time,
                              frame.peak[0],
                              frame.peak[1],
                              frame.positions[0],
                              frame.positions[1],
                              frame.positions[2],
                              frame.positions[3],
                              frame.positions[4],
                              frame.positions[5],
                              frame.positions[6],
                              frame.positions[7],
                              frame.samples[0][0],
                              frame.samples[0][1],
                              frame.samples[0][2],
                              frame.samples[0][3],
                              frame.samples[0][4],
                              frame.samples[0][5],
                              frame.samples[0][6],
                              frame.samples[0][7],
                              frame.samples[1][0],
                              frame.samples[1][1],
                              frame.samples[1][2],
                              frame.samples[1][3],
                              frame.samples[1][4],
                              frame.samples[1][5],
                              frame.samples[1][6],
                              frame.samples[1][7] );
                previousFrame++;
                ports.read.store ( previousFrame, std::memory_order_release );
            }
        }
        if ( samples != 0 && ( !ports.capture || samples - previousSamples >= 12000 ) )
        {
            const unsigned int       window = samples - previousSamples;
            const unsigned long long left   = ports.squares[0].load();
            const unsigned long long right  = ports.squares[1].load();
            std::printf ( "stats frames=%u size=%u samples=%u left_peak=%.6f right_peak=%.6f left_rms=%.6f right_rms=%.6f left_window_rms=%.6f "
                          "right_window_rms=%.6f\n",
                          ports.frames.load(),
                          ports.size.load(),
                          samples,
                          ports.peak[0].load() / 1000000.0,
                          ports.peak[1].load() / 1000000.0,
                          std::sqrt ( left / ( 1000000000.0 * samples ) ),
                          std::sqrt ( right / ( 1000000000.0 * samples ) ),
                          std::sqrt ( ( left - previousSquares[0] ) / ( 1000000000.0 * std::max ( window, 1u ) ) ),
                          std::sqrt ( ( right - previousSquares[1] ) / ( 1000000000.0 * std::max ( window, 1u ) ) ) );
            previousSamples    = samples;
            previousSquares[0] = left;
            previousSquares[1] = right;
        }
        std::fflush ( stdout );
        std::this_thread::sleep_for ( std::chrono::milliseconds ( ports.capture ? 10 : 250 ) );
    }
    if ( ports.overflow.load() )
    {
        std::fprintf ( stderr, "JACK frame capture overflow\n" );
    }
    jack_client_close ( client );
    return 0;
}

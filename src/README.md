<!--
### Copyright (c) 2026

Author(s):
* The Jamulus Development Team

AI generated.
-->

# Main Jamulus codebase

Licensed under the AGPL 3.0 or any later version; full text in [../COPYING](../COPYING).

## Code overview

Jamulus is a client/server system. Each Client encodes the audio from its sound device and sends it to the Server over UDP. The Server decodes every Client's stream and builds a separate mix for each connected Client, using that Client's own fader gains, then re-encodes it and sends it back to be decoded and played out. At both ends, arriving audio packets go through a jitter buffer before decoding (Opus by default; raw audio can bypass the codec).

Background: [Volker Fischer's case study](https://jamulus.app/PerformingBandRehearsalsontheInternetWithJamulus.pdf).

## Directory contents

Code used by both Client and Server:

- [main.cpp](main.cpp) parses the command line and constructs a `CClient` or a `CServer`. The entrypoint of the application.
- [protocol.cpp](protocol.cpp) — Programmatic specification of the protocol. `CProtocol` contains message framing, acknowledgement and retransmission. Wire format: [../docs/JAMULUS_PROTOCOL.md](../docs/JAMULUS_PROTOCOL.md).
- [channel.cpp](channel.cpp) — One connection to a peer. `CChannel` holds the connection state and its receive jitter buffer.
- [socket.cpp](socket.cpp) — The UDP socket shared by all sending and receiving. `CSocket`, `CHighPrioSocket` and the receive thread.
- [buffer.h](buffer.h) — The jitter buffer. `CNetBuf` and `CNetBufWithStats`, including the automatic size decision.
- [settings.cpp](settings.cpp) — Reads and writes the settings XML file. `CSettings`, specialised as `CClientSettings` and `CServerSettings`.
- [util.h](util.h) / [util.cpp](util.cpp) — Shared helpers: `CHighPrecisionTimer` (the Server's frame clock) and About dialog handlers (GUI: [aboutdlgbase.ui](aboutdlgbase.ui)), among others.
- [rpcserver.cpp](rpcserver.cpp) — The JSON-RPC transport. `CRpcServer` accepts TCP connections, checks the secret, and dispatches each method to the handlers that the Client or Server half registers.
- [global.h](global.h) — Project-wide constants (frame size, default port, channel limit) and `CGenErr`.
- [signalhandler.cpp](signalhandler.cpp) — `CSignalHandler` turns SIGINT and SIGTERM into a clean shutdown. On the Server, SIGUSR1 also starts a new recording and SIGUSR2 toggles recording.
- [testbench.h](testbench.h) — `CTestbench` is a manual tool for probing a peer's handling of malformed or unexpected network input, using random protocol messages and arbitrary audio packets; its only instance, in `main.cpp`, is commented out.

Client only:

- [client.cpp](client.cpp) — `CClient` coordinates the Client-side sound backend, channel, socket, protocol, codecs and settings — managing the flow of audio between sound card and Server.
- [sound/](sound/) — The sound layer, one backend per platform. See [sound/README.md](sound/README.md).
- [plugins/audioreverb.cpp](plugins/audioreverb.cpp) — The reverb effect. `CAudioReverb`.
- [analyzerconsole.cpp](analyzerconsole.cpp) — `CAnalyzerConsole`, the dialog that graphs the error rate of each jitter buffer size (GUI and handlers).
- [clientdlg.cpp](clientdlg.cpp) — main GUI handlers (GUI: [clientdlgbase.ui](clientdlgbase.ui));
  - [audiomixerboard.cpp](audiomixerboard.cpp) — GUI and handlers for the mixer-board component widget;
    - [levelmeter.cpp](levelmeter.cpp) — GUI and handlers for `CLevelMeter`, the LED-bar level-meter component widget;
    - [multicolorled.cpp](multicolorled.cpp) — GUI and handlers for `CMultiColorLED`, the status-light component widget.
  - [clientsettingsdlg.cpp](clientsettingsdlg.cpp) — settings handlers (GUI: [clientsettingsdlgbase.ui](clientsettingsdlgbase.ui));
  - [connectdlg.cpp](connectdlg.cpp) — connection handlers (GUI: [connectdlgbase.ui](connectdlgbase.ui));
  - [chatdlg.cpp](chatdlg.cpp) — Chat handlers (GUI: [chatdlgbase.ui](chatdlgbase.ui)).
- [clientrpc.cpp](clientrpc.cpp) — The Client half of the JSON-RPC API.

Server only:

- [server.cpp](server.cpp) — `CServer` coordinates Server-side channels, socket, protocol, codecs and frame timer, plus Directory registration, recording and logging — managing Client connections and building a separate mix for each Client.
- [serverlist.cpp](serverlist.cpp) — Directory registration and the Server list.
- [recorder/](recorder/) — Recording of a session. `CJamController` and `CJamRecorder`.
- [serverlogging.cpp](serverlogging.cpp) — The connection log.
- [serverrpc.cpp](serverrpc.cpp) — The Server half of the JSON-RPC API.
- [serverdlg.cpp](serverdlg.cpp) — main GUI handlers (GUI: [serverdlgbase.ui](serverdlgbase.ui)).
- [threadpool.h](threadpool.h) — `CThreadPool`, the worker pool behind `--multithreading`.

Platform code and resources:

- [android/](android/) — Android debug logging.
- [ios/](ios/) — The iOS application delegate.
- [mac/](mac/) — `CActivity`, which stops macOS throttling the process (App Nap, sleep), and the Dock badge.
- [res/](res/) — Images, icons, flags, instrument pictures and sounds.
- [translation/](translation/) — The `.ts` translation files, and the Windows installer's own strings in `wininstaller/`.

The JSON-RPC API ([rpcserver.cpp](rpcserver.cpp), [clientrpc.cpp](clientrpc.cpp), [serverrpc.cpp](serverrpc.cpp)) is documented in [../docs/JSON-RPC.md](../docs/JSON-RPC.md).

## Channel lifecycle

The Client owns one channel: see `CClient::Start` and `CClient::OnNewConnection` in [client.cpp](client.cpp) for enabling it and exchanging channel information. The Server allocates a channel per peer address in `CServer::FindChannel` and negotiates transport properties in `CServer::OnNewConnection` in [server.cpp](server.cpp).

The receive thread in [socket.cpp](socket.cpp) is the buffer producer: it calls `CChannel::PutAudioData`, which refreshes the timeout; `CClient::AudioCallback` and `CServer::OnTimer` are consumers via `CChannel::GetData`, which detects expiry (see [channel.cpp](channel.cpp)). For outbound audio and explicit disconnects, follow `CChannel::PrepAndSendPacket` and `CChannel::Disconnect`, plus `CClient::Stop` and `CServer::OnCLDisconnection`.

## Threading

| thread | exists | started from | what runs on it |
|---|---|---|---|
| Qt main thread | always | — | the Client or Server GUI, or the Client or Server itself when run with `--nogui` or compiled without the GUI (`CONFIG+=headless`); every protocol message body, parsed and created, on Client and Server; Directory registration; JSON-RPC; and the Server's complete frame cycle (see below) |
| `CSocketThread` | always | `CHighPrioSocket::Start()`, at `QThread::TimeCriticalPriority` | a blocking UDP receive loop. `CChannel::PutAudioData` (Client) or `CServer::PutAudioData` (Server) puts audio packets into the receive jitter buffer synchronously, without decoding. Protocol messages are split across the two threads: `CProtocol::ParseMessageFrame` validates the frame here, then the body is re-emitted as a queued signal and `ParseMessageBody` runs it on the main thread. |
| audio driver threads | Client | the sound driver | the backend callback, which runs `CClient::AudioCallback`: drain the Client's jitter buffer, decode the received stream, encode the sound card input, and send the encoded packet over UDP |
| `CHighPrecisionTimer` | Server, except on Windows | `CHighPrecisionTimer::Start()`, at `QThread::TimeCriticalPriority` | only `emit timeout()` once per frame, plus the absolute-time sleep that paces it |
| `CThreadPool` workers | Server with `--multithreading`, on more than one core | `CServer`'s constructor | jitter-buffer drain/decode and mix/encode/send work, in per-block chunks handed out by `CServer::OnTimer` |
| recorder thread | Server with recording | `CJamController` | `CJamRecorder`, fed by queued `AudioFrame` signals from the frame cycle |
| `QThreadPool` global pool | Client GUI | the connect dialog | one task per listed Server for the ping/info fan-out (`QtConcurrent::run`) |

**The Server's frame cycle runs on the main thread.** The `CHighPrecisionTimer` thread only emits `timeout()`. Its queued slot, `CServer::OnTimer`, coordinates the jitter buffer drain, decode, mix, encode and transmit — on the main thread. The TODO in [util.cpp](util.cpp) notes the same escape from the timer thread. On Windows the pacer is a plain `QTimer`, also main thread. With `--multithreading` the heavy blocks go to the pool, but `OnTimer` waits for them. On a machine reporting one core, `CServer`'s constructor turns the option back off, so no pool thread is created at all.

### Locks

The locks taken from more than one thread:

| lock | protects | taken from |
|---|---|---|
| `CChannel::MutexSocketBuf` | the jitter buffer | put on `CSocketThread`; get from the Client's driver callback or the Server's frame cycle (main thread or pool workers); re-init from the main thread |
| `CSocket::Mutex` | the send path of the shared UDP socket | every `SendPacket()` call: the driver callback (Client), the frame cycle and pool workers (Server), and protocol code on the main thread |
| `CServer::Mutex` | connect and disconnect of channels against the frame cycle | `CServer::OnTimer` holds it while it collects the connected channels and drains and decodes their jitter buffers, and releases it before mix and send; `CServer::PutAudioData` (`CSocketThread`) and the protocol slots (main thread) take it too |
| `CChannel::Mutex` | per-channel state: the enable flag, gain and pan tables, name | setters in protocol slots on the main thread; getters in the Server's frame cycle |
| `CChannel::MutexConvBuf` | the send-side conversion buffer | `PrepAndSendPacket()` on the sending thread; re-init from the main thread |
| `CServer::MutexChanOrder` | channel allocation in `FindChannel` and `FreeChannel` | `PutAudioData` → `FindChannel` and `GetNumberOfConnectedClients()` on `CSocketThread`; protocol slots on the main thread; `FreeChannel` in the Server's frame cycle (main thread or pool workers) |
| `CProtocol::Mutex` | queue of sent but not yet acknowledged messages | protocol code on the main thread; `Reset()` via `CChannel::GetData` on the Client's driver callback or in the Server's frame cycle |
| `CThreadPool::queue_mutex` | the task queue | `enqueue()` on the main thread; the pool workers |

**Smaller locks:**

- `CServer::MutexWelcomeMessage` — the welcome message string. Only `OnNewConnection` and `SetWelcomeMessage` lock it. `OnCLReqServerFeatures`, `OnCLReqWelcomeMessage` and `GetWelcomeMessage` read it without the lock, and all three run on the main thread.
- `CClient::MutexChannels` — Client-side channel number map
- `CClient::MutexGainOrPan` — gain/pan message rate limiter
- `CClient::MutexDriverReinit` — serializes sound device re-initialization
- Sound layer locks (`MutexAudioProcessCallback`, `MutexDevProperties`, per-backend)

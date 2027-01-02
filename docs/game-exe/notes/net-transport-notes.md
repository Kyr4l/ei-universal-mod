> Raw working note, published as written (2026-12-01). The pages of docs/game-exe are the reviewed, current text; where they differ, the pages win. Paths in this note may point at private work files.

# net-transport round: progress note (2026-11-01, stopped early by the user's shutdown)

On disk: `batch-net.tsv` (135 rows, names/purposes verified in dec2), `batch-net-structs.tsv` (178 rows). The page
`docs/game-exe/net-transport.md` is NOT written yet. Everything below was read directly in `dec2/` unless marked [?].

## Key corrections found (put them in the page's "Corrections" section)
- The per-link state (seq / acks / resend / stream chunks / object tables) lives in **NetPeer (0x1168)**, NOT in NetConnection:
  Ghidra typed ParseUpdate / ReadMessage / SendUpdate / AcceptSeq / ReadAcks / WriteAcks / DrainChunks / TakeStreamChunk /
  CheckTimeout / PacketLost / PacketAcked_Rtt / ResendSweep / AllocSeqId / DispatchReplicated with `this = NetConnection`; the
  batch renames them NetPeer::* (Tick, PacketLost, OnPacketAcked, SyncObjectSet, ReleaseReceivedObjects...). The layouts.tsv
  rows "NetConnection +0xC..+0x1160" are NetPeer fields. NetConnection (socket owner, 0x2568+) = {+8 magic, +0xc 60 s peer
  timeout, +0x10 5 s resend clamp, +0x14 75 s id recycle, +0x20 clock, +0x28 peer list, +0x2c/+0x40 class registry, +0x54 NetSocket,
  +0x64 byte[256] reliability mode per kind, +0x164/+0xd64/+0x1964 handler tables}. g_0x79B920 = connection being serviced,
  g_0x79B924 = NetPeer being parsed (the lobby handlers read the sender from it).
- NetServer::AddClient(addr, linkId, rate) (asm checked: arg at stack+0xc = rate clamped 500..50000; send interval = 250/rate s:
  12500 -> 20 ms LAN, 2500 -> 100 ms remote). GetLoginReply = GetRateFor(addr) = 12500 (g_0x783E38) for LAN else 2500 (g_0x783E34).
  Port g_0x783E30 = 8888. Master port default 28004 (NetAddress::FromString default).
- Type 3 packet = "get info" {u8 3, f32 client clock}, echoed in type 5 {u8 5, u32 echo, u32 magic, ServerInfo}; NOT a keep-alive
  (net/README calls it keep-alive; SendKeepAlive renamed SendGetInfo). Keep-alive of a session = the type 0 update itself.
- Login {4, magic, linkId, rate, payload}: payload = the 20-byte password when the server has one (CanAccept reads 20 bytes).
  Accept {6, linkId}; reject {7, linkId, u8 reason 1 full / 2 banned / 3 bad password}; disconnect {1, linkId} both ways.
  Pending accepts expire after 60 s; the peer is created on the FIRST type-0 update from that address (NetServer::v3_OnUpdate).
- Magic 0xDEC0AD07: OnInfo compares the top 24 bits; low byte = protocol version -> ServerInfo +0x20 mismatch flag.
- KeyHash_Derive 0x431300 / BigNum_ModExp 0x431370 / Ripemd128 have NO callers: dead key-exchange code, not a CD check. Not protocol.
- ChunkFile is a plain {u32 tag, u32 length INCLUDING the 8-byte header} nested chunk reader/writer over CFile; no varint.
  The even/odd length rule belongs to GameBuffer::WriteLength 0x4DA380 / ReadLength 0x4DA200 (u8 n*2 or u32 n*2+1),
  MsgStream_WriteLenPrefixed 0x47DA80 / ReadLenPrefixed 0x47DAE0 (same, max 100000) and Stream_WriteEmbeddedStream 0x4A5250
  (u16 n*2 or u32 n*2+1 when >= 0x7531). ChunkFile::ctor has no callers (chunks are driven through sub-objects / Open 0x42D160).
- MsgStream_Decompress2 0x47D7F0 COMPRESSES (calls LzCompress): rename MsgStream_Compress; world-client-players.md cites it at
  0x4A5790 (wrong address) and as a decompressor.
- DeltaCodec 0xa0 = {baseA +0, baseB +0x28, deltaA +0x50, deltaB +0x78} (four CMemStreams); every field is written against BOTH
  bases; g_0x7A9784 / g_0x7A9780 = update base A / B after the write; the reader uses g_0x7A9794 (active base) + g_0x7A9798 (bit
  stream). DeltaCodecSet {+4 codec array, +8 count, +0x14/+0x16/+0x18 masks, +0x20 state, +0x22 in stream, +0x24 packedA,
  +0x4c packedB}; BeginSlot = StreamReader::SetMode01 0x47FBF0, BeginRead = SetModeDelta 0x47FD80, Pack 0x47FE90 writes
  u16 mask + the per-slot deltas. Users: CMapObject / CLeverObject / CTorchObject WriteNetState/ReadNetState (0x50EAxx, 0x52B5xx,
  0x52C1xx), CUnit::ResetFields; stack DeltaCodecs in CPlayerClient::OnMsg0E_MovePath / CPlayerServer::SendMsg0E_MovePath and
  CEffect::WriteNetStateA / ReadDelta / InitNetStream (0x675Bxx). NetSection_WriteBytes 0x47DCA0 = DeltaWriter::WriteBytes,
  DeltaReader::Read 0x47E000 = the byte-array reader (73 callers = every ReadNetState field).
- LZ format fully decoded (see batch rows LzCompress / LzDecompress / EmitMatch): u32 raw length, bit-flag tokens LSB-first,
  flag byte reserved inline, literal byte / match {length prefix tree, distance prefix tree}, 1 KB ring window kept across
  messages (one LzCompressor per direction in CPlayerClient/Server +0x88 / +0x28b0).
- Lobby wire catalogue: kinds 1..17 = RegisterMessageFactory 0x4142F0 (see its batch row); handlers per side in the LobbyServer::ctor
  and LobbyClient::ctor rows. Kind 2 = chat line (OnAddressLine renamed OnChatLine), kind 3 = {host "ip:8000", zone} (LobbyClient
  +0x25ec, used by RequestMpMapChange kind 5), kind 13 = chunk request (OnKind13 -> OnChunkRequest), kinds 15/16/17 = the
  player-to-player item EXCHANGE (ObjListMessage record with BlobMessage heroes, ObjPairMessage pair; CExchangeScreen), not "party
  upload" (the in-game party upload is CPlayerClient msg 0x08: world-client-players.md).
- File transfer: server AddFileTransfer splits a file into 64-byte RefBlobMessage chunks; client OnFileTransferAdded sends a
  TwoRefMessage request (kind 13) unless the map folder exists; the server replicates only the requested transfer's chunks (group 1);
  OnChunkReceived reassembles when all chunks are present -> Game_LoadWorldMapStreams.
- Master server: UDP heartbeat every 20 s (SendMasterHeartbeat: NetPlayerInfo::Write record, raw, no type byte) to g_0x79BED8:28004;
  reply type 0xFF {u32 request id, u32 public address}; the server LIST comes over TCP (TcpStream 0x440C60 / Poll 0x440DE0,
  CConnectProgressWin) as {u32 raw length, LZ(records {sockaddr[16], NetPlayerInfo})} parsed by LobbyClient::OnServerInfoPacket.
- Client login retry: SendLogin every 0.1, 0.2, 0.4 ... s (doubling), "Connection failed" when the interval exceeds 3 s.
- Update packet (verified): u8 0, u16 seq, u16 ack, u32 ackBits, u16 chunkOffset, u8 chunkLen, chunk, u8 n, then n messages
  {flag bit (byte reserved per 8), u8 kind, u16 id, payload}; packet limit 1024 bytes (SendUpdate size check); chunk <= 255.
  Reliability: entry version vs object version; mode byte 0 (all lobby kinds) = re-send only after PacketLost (RTT timeout
  mean+3*stddev clamped 0.1..5 s); removals are re-sent until acked and their ids recycled after 75 s.

## DONE (read in dec2): 0x412xxx NetMessage classes + ServerInfo, LobbyServer ctor/handlers/Gather/Tick/CanAccept/FillServerInfo/
heartbeat/OnMasterPacket/SetMap/UnloadMap/OnMapRecord/AddFileTransfer/pair handlers, LobbyClient ctor registrations + PerFrame/
Gather/SendNamedEvent/FillParty/OnChunkReceived/OnFileTransferAdded/ApplyPlayerEvents/OnChatLine + the 14 unnamed stub handlers
(objdump'd: 0x41E460.. 0x41F3A0, described in the LobbyClient::ctor row), whole transport 0x433xxx-0x437xxx and 0x441xxx-0x443xxx,
NetSocket, GameBuffer core (0x4DA7F0/740/860/5C0, 0x4DA380/200), NetCursor 0x4DA490, ChunkFile core, LZ (InitTables, EmitMatch,
Compress, Decompress), KeyHash/BigNum callers, MsgStream family purposes (list read, 0x47DAE0/0x47D970/0x47BAD0/0x47BB70/
0x4796B0/0x479810/0x47A8B0/0x4782E0 read), delta codec (all of 0x47E000-0x480000 listed, core read), OnServerInfoPacket (rz dec).

## NOT yet done
- batch-net.tsv rows for: the remaining LobbyServer small functions whose purposes are already fine (PostChat, KickPeer, BanPeer,
  SetPassword, Find*...: keep), the MsgStream family (purposes fine; maybe rename MsgStream73C8F8::* to FileMsgStream::*),
  TcpStream / CTcpNetDriver (ConnectBlocking is used by CWorldClient::ConnectToLobbyHost 0x566DC0 = the lobby->game handover:
  PeerMsgStream over the NetPeer; AcceptNewClient / ConnectAsync have no callers), HuffmanCoder (no caller of RebuildCodes: likely
  unused), GameException / FatalError (purposes fine), the STL instantiations (leave).
- Not read: CWorldClient::ConnectToLobbyHost 0x566DC0 and CWorldServer::AcceptPlayers 0x58DAF0 (handover: cite world-server.md 2.6
  and world-client-players.md 2), CTcpNetDriver::SyncPeers 0x479E30 body (purpose exists), CMapObject::WriteNetState 0x50EAxx
  (DeltaCodecSet slot semantics per object kind), TcpStream::Poll detail, um-bot net.hpp cross-check (it assumes 8888, 12500,
  cookie, 0x8000 seq window: consistent), docs/multiplayer-protocol.md line-by-line corrections.
- structs: LobbyServer / LobbyClient field rows (all offsets are in the batch-net.tsv ctor rows; copy them into struct rows),
  NetClient fields (+0x2568 addr, +0x2578 login buffer, +0x2594 linkId, +0x2598 state 0/1/2, +0x259c reject reason, +0x25a0 retry
  timer, +0x25a4 retry interval, +0x25a8 server info list, +0x25ac NetServerRecord vector 0x2c, +0x25bc pending addr list,
  +0x25c0/+0x25c4 requeue, +0x25d0 round robin), SentPacket record, StreamChunk node, CMemStream (no new fields), MsgStream family.

## Page outline planned (docs/game-exe/net-transport.md, 400-700 lines)
1 How to re-implement it (8 bullets: UDP 8888, handshake 3/5/4/6/7, update packet, reliability, stream chunks, lobby objects,
  handover to CPlayerClient via PeerMsgStream, dead crypto). 2 Conventions table (LE, C strings with NUL in Join/player record but
  WITHOUT NUL in single-string kinds 6/7/8/9, ids u16 per kind, seq u16 unwrapped, time = seconds floats, rate bytes/s).
3 Call chain (Net_TickAll -> vt[14] Tick -> Receive -> dispatch by type byte -> NetPeer::Tick -> SendUpdate). 4 Transport: 4.1 sockets,
4.2 packet types table, 4.3 handshake + states, 4.4 update packet layout, 4.5 sequence/ack, 4.6 reliability & resend, 4.7 stream chunks
(the in-game link), 4.8 object replication (entries, ids, WriteRef/ReadObjectRef), 4.9 timeouts/rates. 5 Lobby: 5.1 objects per side,
5.2 message catalogue table (kind, class, size, payload, sender, created/updated/removed handlers), 5.3 join/leave/host, 5.4 chat,
5.5 maps/quests (named events _1/_2/_3, kinds 8/9/3/10), 5.6 file transfer, 5.7 exchange (15/16/17), 5.8 master server, 5.9 handover
to the game. 6 Primitives: GameBuffer/NetCursor, length prefixes, ChunkFile, LZ format, delta codec, MsgStream family, Huffman
(unused?), dead crypto, GameException. 7 What is not known. 8 Corrections. 9 Function index.

## Resumed round (2026-11-01, second agent): DONE
- Page written: docs/game-exe/net-transport.md (608 lines). batch-net.tsv now 220 rows, batch-net-structs.tsv 309 rows (LobbyServer,
  LobbyClient, NetClient, PendingAccept, SentPacket, StreamChunk, IdAllocator, TcpStream, RefListPair, IMsgStream family, TcpSocketRef,
  HuffmanCoder, NetServerRecord, NetPeerInfo, GameException, LzInputAdapter; CORRECTIONS: ObjListMessage +0x18 money / +0x24 nonce,
  BlobMessage = offered item, DeltaCodecSet inStream +0x1c).
- New facts (asm-checked): SendUpdate budget = NetPeer +0x50 = 220 bytes (Tick pushes [esi+0x50]); chunk = budget - 16 = 204 max; the
  0x400 reserve is not a limit. Frame length u32 is written by MsgStreamBase::v8_SendBuffered, MsgStream_Compress writes {raw len, LZ}.
  Stream slot 4 = IsAlive (returns 1 when the peer is alive: the old IsEof comments were inverted). SyncPeers gate = IsPeerInGame =
  player state 3 + bytes in the in stream; ConnectBlocking discards queued frames. Lobby_SendMapFiles transfers only maps\<quest>.mq;
  Game_LoadWorldMapStreams 0x5813A0 WRITES the received file. +0x28 of the player record is the host flag (IsPeerLoaded ->
  IsPeerHost, SendToUnreadyPlayers -> PostSystemChatToNonHosts). HuffmanCoder has no ctor and no caller (dead). The TCP driver paths
  (AcceptNewClient / ConnectAsync / TcpMsgStream) have no callers; the live "CTcpNetDriver" this is RefListPair 0x73F3A8 (CWorld +0x60).

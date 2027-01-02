# Net, player and party class notes (game.exe, Russian build)

> **Partly superseded. Read these pages first:**
>
> - [net-transport.md](net-transport.md) replaces this page for the transport and lobby layouts. It corrects the NetPeer
>   field meanings. The in / out buffers were swapped on this page. The crypto and Huffman code is dead. It also
>   corrects LobbyClient +0x2604 / +0x2614 / +0x2620 / +0x2690.
> - [world-client-players.md](world-client-players.md) corrects the CPlayer / CPlayerClient / CPlayerServer layouts.
>   CPlayerClient is 0x50F8 bytes and has no DeltaCodec member. CPlayerServer +0x50F8 holds the known objects, +0x510C
>   the visible units and +0x5120 the party status mode. CPlayer +0x118 holds the synced item ids.
>
> Where this page and those pages disagree, those pages are right.

This page holds raw notes on the net, player and party classes. They come from reading the modules 0x411000-0x433000,
0x433000, 0x474000, 0x47E000, 0x664000 and 0x65F000. The function names are in [functions.tsv](functions.tsv). This page
keeps the layouts that the one-line purposes in that file cannot hold.

The page covers, in order: the streams, the delta codec, the UDP object replication (NetPeer, NetConnection, the
messages), the lobby, the in-game protocol and CParty. The claims on this page carry no confidence tags. The terms
vtable and slot are explained in the [glossary](STYLE.md#glossary). "vt" means vtable, "ctor" constructor and "dtor"
destructor.

## Streams

### IStream

IStream has the vtable 0x73BDB0 with 8 slots:

| slot | method |
|---|---|
| 0 | dtor |
| 1 | Read(buf,n) |
| 2 | Write(buf,n) |
| 3 | Seek(pos) |
| 4 | GetSize |
| 5 | GetPos |
| 6 | Clear |
| 7 | CopyFrom |

### CMemStream

CMemStream has the vtable 0x73C960. Its base vtable is 0x73BD90.

| offset | field |
|---|---|
| +0 | vt |
| +5 | ok byte |
| +0xc | bit byte |
| +0x10 | bit mask (0x80) |
| +0x14 | bit pos (-1) |
| +0x18 | buf |
| +0x1c | cap |
| +0x20 | pos |
| +0x24 | size |

- Constructors: 0x41DD70 and 0x66C4F0. Destructor: 0x4173D0.
- Clear 0x417350. SetSize 0x4A54D0.
- Bit I/O: `BitWriter_PutBit` 0x47DFC0, `BitWriter_Flush` 0x4A5610, `BitReader_GetBit` 0x47EAE0.
- Chunks with a length prefix:
  - 0x4A5250 writes them.
  - `MsgStream_ReadLenPrefixed` 0x47DAE0 reads them. The prefix is 1 or 4 bytes. Bit 0 set means the long form. The
    maximum is 100000 bytes.

### CFileStream and CFile

- CFileStream (vt 0x73C8D8) is an IStream over a CFile at +0xc.
- CFile is {vt, hFile, bCloseOnDelete, CString name}.
  - Constructor 0x701036. Destructor 0x70112B.
  - Open is slot 8. Read is at +0x34. Write is at +0x38.

### The MsgStream family

The interface IMsgStream has the vtable 0x73C8A4 with 13 slots.

| class | vtable | size and fields |
|---|---|---|
| FileMsgStream | 0x73C8F8 | 0x30 bytes. CFileStream at +0xc. +0x28 is a list of 0x30-byte nodes that hold CMemStreams. +0x2c is the link |
| DualFileMsgStream | 0x73C92C | 0x44 bytes |
| MsgStreamBase | 0x73C9C8 | |
| PeerMsgStream | 0x73C990 | |
| TcpMsgStream | 0x73CA10 | 0x54 bytes. CFileStream at +0xc. CMemStream at +0x28. +0x50 is a ref to a NetPeer or to a TcpSocketRef 0x73CA00 {vt, count, socket} |

Slots that all of them share:

| slot | method |
|---|---|
| 6 | HasPacketHeader |
| 7 | CountPackets |
| 8 | SendBuffered (calls vt[13]) |
| 9 | PopPacket |

Slots of PeerMsgStream:

- 10 PullFromPeer: reads from NetPeer +0x1148.
- 11 FlushToPeer.
- 13 Write: writes into NetPeer +0x112c.

In TcpMsgStream, slot 13 is send().

net-transport.md says that the meanings of NetPeer +0x112c and +0x1148 are the other way round (see the note at the top).

### CTcpNetDriver

- +8 is a list of PeerMsgStreams. +0xc is another list.
- The connect task is a TcpAsyncTask (0x73CA08 / 0x73CA0C).
- AcceptNewClient 0x47CFA0. SyncPeers 0x479E30. TakeConnectResult 0x47CAA0.
- ConnectAsync 0x47C8E0. It runs the thread 0x47C680. The default port is 8000.

### LZ, Huffman and crypto

- LzCompress 0x430450 uses a 1 KB ring window. LzDecompress is 0x430960.
- The LzCompressor state is 0x2828 bytes. Reset 0x42FCA0. EndAndReset 0x6671A0.
- HuffmanCoder is 0xc08 bytes: codes +0, lengths +0x400, freq +0x800, root +0xc04. BuildTree is 0x47A8B0.
- BigNum_ModExp 0x431370, Ripemd128_Compress 0x4319E0 and KeyHash_Derive 0x431300 make the session key.

net-transport.md says that the Huffman and crypto code is dead (see the note at the top).

### ChunkFile

ChunkFile has the vtables 0x73BE94 / 0x73BE9C.

| offset | field |
|---|---|
| +0 | vt |
| +4 | tag |
| +8 | consumed |
| +0xc | length |
| +0x10 | start |
| +0x14 | parent chunk |
| +0x18 | CFile |

- Slot 0 is OnChunk. Slot 1 is GetFile.
- Consume 0x42BF00, BeginChunk 0x42BF50, EndChunk 0x42BFB0, NextChunk 0x42C0B0, ForEachChunk 0x42C140.

## Delta codec (unit state replication)

The delta codec sends the state of the units as changes against a base snapshot.

- DeltaCodec is 0xa0 bytes.
  - +0 / +0x28: the base snapshots.
  - +0x50 / +0x78: the delta bit streams.
  - ctor 0x66A300, dtor 0x66A280.
- Globals:
  - g_0x7A9794: the active base.
  - g_0x7A9798: the active bit stream.
  - g_0x7A9784 / g_0x7A9780: update flags.
- Writers:
  - DeltaWriter_WriteFloat16 0x47F1E0.
  - WritePos3D 0x47E3A0. It stores x and y as (v+16)*120.46875 and z as (v+32)*341.32812.
  - WriteVec3F16 0x47F4D0.
  - WriteFloatRange 0x47EF80.
- Readers: 0x47F3D0 / 0x47E930 / 0x47F7F0.
- Begin / End: 0x47FA40 / 0x47FAA0 / 0x47FAF0.
- DeltaCodecSet::Pack 0x47FE90, Reset 0x47FB70, SetMode 0x47FD50.
- MoveState_WriteNet 0x5C7DB0 writes section 10.

## NetPeer and NetConnection (UDP object replication, lobby level)

### NetPeer

NetPeer has the vtable 0x73BF38 and is 0x1168 bytes. ctor 0x432DA0, dtor 0x433320, Clone 0x433060.

net-transport.md corrects the meanings of several fields below (see the note at the top).

| offset | field |
|---|---|
| +8 | short tick |
| +0x20 | id / flag |
| +0x24 | timeout. It comes from the registry g_0x79B920 +0x10. The default is 5.0 s |
| +0x54 | 256 x {`vector<short>`, short} |
| +0x1054 | list |
| +0x105c | tree: id -> object |
| +0x1068 | tree: object -> NetPendingEntry (0x73BF4C) |
| +0x1074 | 11 trees, one per kind |
| +0x10f8 / +0x10fc | lists of 0x120-byte nodes |
| +0x1100 | ScriptRefTree (pending replicated objects) |
| +0x110c | PairTree: object -> {short id, byte kind} |
| +0x112c | incoming GameBuffer |
| +0x1148 | outgoing GameBuffer |

Methods: ReadObjectRef 0x435820, RegisterObject 0x434110, SetObjectId 0x4352F0.

### NetConnection

NetConnection has the vtable 0x73BF5C. ctor 0x436770. The dtor 0x436A50 sends the disconnect message {1, peer id}.

| offset | field |
|---|---|
| +8 | protocol magic 0xdec0ad07 |
| +0x28 | peer list (0xc-byte nodes) |
| +0x2c | class hash: vtable -> class id |
| +0x40 | hash: id -> creator |
| +0x54 | NetSocket (UDP) |
| +0x164 | handler table for "created" |
| +0xd64 | handler table for "updated" |
| +0x1964 | handler table for "removed" |

- The handler tables are indexed by class id * 0xc. AddHandler 0x4377D0(table, classId, cb) adds an entry.
- NetSocket: the ctor 0x4407F0 calls WSAStartup / gethostbyname. Open 0x4409A0 sets SO_BROADCAST. dtor 0x440940.
- NetClassRegistry::Register 0x42A890.
- NetAddress::ToString 0x440690 / FromString 0x440440. The default master port is 28004.
- NetServer_TickPeerTimeouts 0x47C010 uses a timeout of 30 s.

### Net messages

The NetMessage base class has the vtable 0x73BC10 with 6 slots:

| slot | method |
|---|---|
| 0 | dtor |
| 1 | ref |
| 2 | Reset |
| 3 | Clone |
| 4 | Write(cursor*) |
| 5 | Read(cursor*) |

The message classes:

| class | vtable | size and fields |
|---|---|---|
| JoinMessage | 0x73BBF8 | 0x34 bytes |
| ChatMessage | 0x73BC28 | |
| NamedEventMessage | 0x73BC40 | |
| TwoRefMessage | 0x73BC58 | 0x14 bytes |
| TwoStringMessage | 0x73BC70 | 0x3c bytes. A player record: name, +0x24, ready byte +0x28, id +0x2c |
| IdStringMessage | 0x73BC88 | A chat line: id +0xc, text +0x10, peer ref +0x1c |
| StringPairMessage | 0x73BCA0 | |
| TwoRefMessage2 | 0x73BCB8 | |
| StringMessage | 0x73BCD0 | The map name |
| StringDwordsMessage | 0x73BCE8 | A variable: name, value +0x18, serial +0x1c |
| StringMessage2 | 0x73BD00 | The current map |
| ListStringMessage | 0x73BD18 | A file transfer: chunk count +0xc, size +0x10, name +0x14, chunk refs +0x20 |
| RefBlobMessage | 0x73BD30 | 0x54 bytes: owner +0xc, index +0x10, 64-byte payload +0x12 |
| RefDwordsStringMessage | 0x73BD48 | A player event: player ref, kind, value, string |
| ObjPairMessage | 0x73BD60 | 0x28 bytes: 4 refs, byte +0x1c, +0x20 / +0x24 |
| BlobMessage | 0x73BD78 | CMemStream at +0xc |
| ObjListMessage | 0x73BDD0 | 0x34 bytes. A pairing record: ref vector +0xc, +0x18.. +0x24, refs +0x28 / +0x2c, byte +0x30 |
| ServerInfo | 0x73BB28 | 0x48 bytes: NetPeerInfo +8..+0x24, name +0x28, +0x34, map +0x38, bytes +0x44..+0x46 |
| NetPeerInfo | 0x73BB40 | |

## Lobby

The lobby classes derive from the net classes. A ctor sets the base vtable first.

| base class | vtable | derived class | vtable |
|---|---|---|---|
| NetClient | 0x73BE30 | LobbyClient | 0x73BDEC |
| NetServer | 0x73BBB4 | LobbyServer | 0x73BB70 |

### NetClient

| offset | field |
|---|---|
| +0x2568 | address |
| +0x2578 | login GameBuffer |
| +0x2594 | session id |
| +0x2598 | state |
| +0x25a8 | server info list |
| +0x25ac | vector of NetServerRecord (0x2c bytes: address + GameBuffer) |
| +0x25bc | list of pending keep-alives |

Methods: TickDiscovery 0x442180, BeginConnect 0x442980, AddServerInfo 0x4428A0, SetServerList 0x442300, OnServerFound
0x442590, RemoveServer 0x4427F0, dtor 0x41C530.

### LobbyServer

ctor 0x412D80, dtor 0x417BC0.

| offset | field |
|---|---|
| +0x2568 | pending joins |
| +0x2570 | heartbeat timer |
| +0x2574 | public flag |
| +0x2578 | public address |
| +0x257c | master address |
| +0x258c | chat counter |
| +0x2590 | players (TwoStringMessage) |
| +0x2594 | chat lines (at most 50) |
| +0x2598 | file transfers |
| +0x259c | chunk records |
| +0x25a4 | peer records {+0xc player, +0x10 peer} |
| +0x25a8 | current map (StringMessage2) |
| +0x25ac | map list |
| +0x25b0 | variables |
| +0x25b4 | timed player events (60 s) |
| +0x25b8 | pairing records |
| +0x25bc | ObjPairMessages |
| +0x25c0 | timed list |
| +0x25c4 | ban list |
| +0x25c8 | server name |
| +0x25d4 | map name |
| +0x25e0 | max players (8) |
| +0x25e8 | password[20] |
| +0x25fc | master request id |

| slot | method |
|---|---|
| 10 | OnMasterPacket |
| 11 | OnPeerTimeout |
| 12 | OnPeerDisconnect |
| 13 | GatherReplicated |
| 14 | Tick |
| 15 | FillServerInfo |
| 16 | CanAccept. It returns 1 (ok), 2 (banned) or 3 (bad password) |

Methods: SetMap 0x4186F0, UnloadMap 0x418CC0, RefreshMapList 0x418530, AddFileTransfer 0x419A00, PostChat 0x41A310,
PostSystemChat 0x41A490, SendMasterHeartbeat 0x41AA10, KickPeer 0x41A550, BanPeer 0x41A620, OnPairRecordAdded 0x41B7A0,
OnPairRecordRemoved 0x41BA30, ConfirmPlayerPair 0x41B970.

### LobbyClient

ctor 0x41BC40, dtor 0x41CA10. net-transport.md corrects +0x2604, +0x2614, +0x2620 and +0x2690 (see the note at the
top).

| offset | field |
|---|---|
| +0x25d8 | players |
| +0x25dc | chat |
| +0x25e0 | transfers |
| +0x25e4 | chunks |
| +0x25e8 | requests |
| +0x25f0 | request ref |
| +0x25f8 | maps |
| +0x25fc | variables |
| +0x2600 | join message |
| +0x2604 | keyed refs |
| +0x2608 | player events |
| +0x260c | local pairing record |
| +0x2610 | pairing records |
| +0x2614 | party list (0x160-byte nodes: three 0x70-byte CParty blocks) |
| +0x2618 | pair confirmation |
| +0x2620 / +0x2690 | party blocks |

- Slot 13 is GatherReplicated 0x41D050. Slot 16 is NewServerInfo 0x41D420.
- OnChunkReceived 0x41ECC0 sorts the chunks and saves them through 0x5813A0.
- OnFileTransferAdded 0x41EAC0.
- ApplyPlayerEvents 0x41CD80. The event kinds 0..4 are: ? (unknown), money, give item, take item, clear.
- LoadPartyFromMirror 0x41DDC0, ConfirmPair 0x41E0A0, CreateLocalRecord 0x41E270.

## In-game protocol (module 0x664000)

[world-client-players.md](world-client-players.md) corrects the layouts of CPlayer, CPlayerClient and CPlayerServer
(see the note at the top).

### CPlayer

CPlayer has the vtable 0x743104 and is 0x134 bytes. ctor 0x664BF0.

| offset | field |
|---|---|
| +0xc | id |
| +0x1c | owner (short refcount) |
| +0x20 | connection: CPlayerClient / CPlayerServer. Its slots 13..22 are callbacks |
| +0x24 | player id |
| +0x28 | unit hash: id -> CUnit. count +0x38, max +0x3c |
| +0x40 | tracked unit hash (the party units) |
| +0x58 | object hash. count +0x68, max +0x6c |
| +0x70 | CParty block |
| +0xa0 | |
| +0xa4 | |
| +0xc0 | money |
| +0xc4 | named value table |
| +0xd8 | map name |
| +0xdc | entry |
| +0xe0 | item CList (0xc-byte assocs) |
| +0x100 / +0x104 | game state (new / previous) |
| +0x108 | |
| +0x10c | log flag |
| +0x110 | |
| +0x114 | id CList (vt 0x743138) |
| +0x130 | flags |

### CPlayerClient

CPlayerClient has the vtable 0x743180. This page gives its size as 0x5128 bytes. world-client-players.md gives
0x50F8 (see the note at the top).

| offset | field |
|---|---|
| +0x20 | state |
| +0x24 / +0x28 | handler table / its count (DispatchPackets 0x667970) |
| +0x34 | receive CMemStream |
| +0x5c | send CMemStream |
| +0x84 / +0x85 | lobby bytes |
| +0x88 and +0x28b0 | LzCompressor |
| +0x2898 | DeltaCodec |
| +0x50d8 | party unit id array (aligned) |
| +0x50e8 | 4 dwords |

To send, the client writes into +0x5c (vt slot 2 = Write). Then FlushSendStream 0x667810 compresses the data and
calls vt[8] of the owner's net object (+0x1c).

Client -> server opcodes:

| opcode | meaning |
|---|---|
| 2 | start file |
| 3 | |
| 4 | leave |
| 5 | |
| 6 | string |
| 0x10 | flag |
| 0x30 / 0x31 / 0x36 (order) / 0x3a | id lists |
| 0x32 / 0x33 | use weapon (decrements the charges of subtype 8) |
| 0x34 / 0x35 | |
| 0x39 | |
| 0x3b | |
| 0x50 | party (MpFile::Write) |

### CPlayerServer

CPlayerServer has the vtable 0x743280.

| offset | field |
|---|---|
| +0x20 | state (1 in game, 3 leaving) |
| +0x48 | send CMemStream |
| +0x70 | in-world flag |
| +0x88 / +0x28b0 | LzCompressor |
| +0x50d8 | unit id array |
| +0x50f8 / +0x510c | object arrays: known / visible (UpdateKnownObjects 0x66E130) |
| +0x5110 / +0x5114 | party unit array |
| +0x5120 | danger level (1 low stats, 2 combat) |
| +0x5124 | party resend countdown (900..1800) |

The handlers read the current packet stream g_0x7C83D0.

Server -> client opcodes:

| opcode | meaning |
|---|---|
| 2 | blob |
| 4 | position |
| 7 | |
| 8 | change map (name + entry) |
| 0xb | |
| 0xd | string |
| 0xe | move state (delta) |
| 0xf | move |
| 0x12, 0x15, 0x16, 0x18, 0x19 | |
| 0x40 | units (SendMsg40_Units) |
| 0x41 | figures |
| 0x42 | untrack |
| 0x43 | |
| 0x50 | objects |
| 0x51 | |
| 0x52 | remove objects |
| 0x60 | party status |
| 0x70..0x73 | owner flag bits |
| 0x80 | party (MpFile) |
| 0x81 | named value |
| 0x82 | name |
| 0x83 | party |

### CMappedResource

CMappedResource has the vtable 0x7432E0. A derived class has 0x743300.

| offset | field |
|---|---|
| +0 | vt |
| +4 | header: magic 0x019ce23c |
| +8 | entry count |
| +0xc | data offset |
| +0x10 | data size |
| +0x14 | entry table. 0x16 bytes per entry: name hash?, +4 size, +8 offset |
| +0x18 | data |
| +0x24 | file handle |
| +0x28 | mapped base |
| +0x2c | writable |
| +0x30 | hash: buffer -> entry |
| +0x44 | hash: name -> entry |

An entry is 0x1c bytes: {std::string name, buffer +0xc, size +0x10, refcount +0x14, offset +0x18}.

| slot | method |
|---|---|
| 1 | Open(path, writable) |
| 3 | Release |
| 4 | OpenFile(name, &size) |
| 5 | CloseFile(buffer) |

## CParty (module 0x65F000)

### CParty

CParty has the vtable 0x743000 and is 0x70 bytes. ctor 0x661050, dtor 0x6611D0. Its base vtable 0x74306C is an
"object container" with the slots 13..26. CPlayer +0x70 is a CParty.

| offset | field |
|---|---|
| +0xc | -1 |
| +0x1c / +0x20 / +0x24 / +0x28 | managers. The getters are the slots 18 / 16 / 22 / 17. Slot 24 is CreateObject (a clone) |
| +0x2c | HeroRecordArray (vt 0x742FF4): data +0x30, count +0x34 |
| +0x40 | party item array (aligned). Item +0x48 is the stack count |
| +0x50 | money |
| +0x54 | named value hash: the party variables and the `"z.<zone>"` visited flags |
| +0x68 | map name (CString) |
| +0x6c | |

- PartySlot is a CParty plus a file name CString at +0x70. It is 0x74 bytes.
- PartyStore is {CString dir, `vector<PartySlot>`, CParty +0x10, CString +0x80}. It loads the "*.mp" files with
  MpFile::Load.

### HeroRecord

HeroRecord is 0x784 bytes. ctor 0x65F5F0, dtor 0x65F740.

| offset | field |
|---|---|
| +0 | display name (CString) |
| +4 | model name (CString). +0x1c is its hash id |
| +8 | class name (CString) |
| +0xc | CString |
| +0x10 | CString |
| +0x14 | prototype name (CString) |
| +0x18 | the last applied prototype (CString) |
| +0x20 | stats block (0x704 bytes, UnitStats_ReadSave) |
| +0x724 / +0x728 / +0x72c | floats: 0.8 / 0.2 / 1.0 from the prototype |
| +0x730 | inventory (aligned item array) |
| +0x740 | weapon slots (aligned item array). Item +0x48 is the ammo count |
| +0x750 | armor pieces (aligned item array) |
| +0x760 | quick slots: spells, scrolls, potions (aligned item array). They are created with the +0x24 manager |
| +0x770 | 2 |
| +0x774 | |
| +0x778 | byte |
| +0x77c | -1 |
| +0x780 | 1 |

The fields +0x770..+0x780 depend on the save version: > 0x50, > 0x5a, > 0x60, > 0x6a.

### MpFile

MpFile::Read 0x6618C0, Write 0x661C10 and Load 0x662DD0 serialize a CParty to a CMemStream. The net party sync (0x50 /
0x80 / 0x83) uses them.

## Corrections to earlier notes

This page was written on 2026-10-17. At that time it was meant to be rewritten into docs/game-exe/net.md. Later pages
took over its parts instead.

| date | wrong on this page | right |
|---|---|---|
| 2026-11-01 | the NetPeer field meanings, the in / out buffers (+0x112c / +0x1148), the crypto and Huffman code as live code, LobbyClient +0x2604 / +0x2614 / +0x2620 / +0x2690 | see [net-transport.md](net-transport.md): the buffers are swapped, the crypto and Huffman code is dead |
| 2026-10-27 | the CPlayer / CPlayerClient / CPlayerServer layouts | see [world-client-players.md](world-client-players.md): CPlayerClient is 0x50F8 with no DeltaCodec member; CPlayerServer +0x50F8 known objects, +0x510C visible units, +0x5120 party status mode; CPlayer +0x118 synced item ids |

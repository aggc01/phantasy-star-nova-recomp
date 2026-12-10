# Ad hoc multiplayer: how the game does it, and what the runtime lacks

26 November 2026. A map from the recompiled code (`recomp/game_part52.c`, `game_part75.c`), before any implementation.

Phantasy Star Nova's multiplayer is ad hoc co-op for up to four Vitas: a lobby with a host and guests
(`ConnectLobby_Host`, `ConnectLobby_Guest`), parties of two to four (`PARTY_2`…`PARTY_4`) and party quests. It uses no
PSN matchmaking: the game imports only `SceNet`, `SceNetCtl`, `SceNpManager` and `SceNpTrophy`. All of its ad hoc code is
one class, `AdhocPortonPSV` (`Network/Source/Network/AdhocPortonPSV.cpp`), at 0x81b17c00–0x81b18500, plus its send and
receive at 0x81ffd900.

## What the game does

1. **Registers for ad hoc state changes:** `sceNetCtlAdhocRegisterCallback` (0x81b17ca6).
2. **Joins the group through the system dialog:** `sceNetCheckDialogInit` (0x81b18232) with a 0xe0-byte param, SDK
   0x03150021, mode 1 at +0x50 (ad hoc connection) and a 9-byte group name copied to +0x54 from its own object. The
   dialog is what creates or joins the ad hoc group. Every copy joins the same group; host and guest are decided by the
   game's own messages afterwards.
3. **Gets its own ad hoc address:** `sceNetCtlAdhocGetInAddr` (0x81b17f86).
4. **Opens one socket:** `sceNetSocket(name, 2, 6, 0)` (0x81b183a6): type 6, the Vita's UDP P2P. Binds it to its own ad
   hoc address, port 3658 (0xe4a), with a virtual port of its choosing (0x81b1840c).
5. **Lists the other players:** `sceNetCtlAdhocGetPeerList` twice (0x81b18482, 0x81b184ae): once with no buffer for the
   size, then into a 0x4b0-byte buffer of peer entries.
6. **Talks to each player directly:** `sceNetSendto` to a peer's address from the list, port 3658 and the virtual port
   (0x81ffd96e); `sceNetRecvfrom` for theirs. No broadcast, no server, no TCP (`sceNetConnect`, `Listen` and `Accept` are
   imported but never called).
7. **Leaves:** `sceNetCtlAdhocDisconnect` (three call sites).

The group's member list is the only way copies find each other.

## What the runtime does with each call today

| Call | Runtime | Effect |
| --- | --- | --- |
| `sceNetCheckDialog*` (ad hoc mode) | finishes at once with OK (`apputil.c`, `DIALOG(DLG_NETCHECK)`) | the game believes it joined |
| `sceNetCtlAdhocRegisterCallback` | returns an id, never calls it (`net.c`) | no join or leave events |
| `sceNetCtlAdhocGetState` | always 0, disconnected | |
| `sceNetCtlAdhocGetInAddr` | not implemented: returns 0, writes nothing | no address |
| `sceNetCtlAdhocGetPeerList` | not implemented: returns 0, writes nothing | nobody else in the group |
| `sceNetCtlAdhocDisconnect` | not implemented: returns 0 | |
| type 6 P2P sockets, `sendto`/`recvfrom` | implemented over UDP (`net.c`, the P2P mux on 3658) | ready |

So the sockets are ready; the group layer above them is missing.

## What multiplayer needs

**Stage 1, one network (closest to the Vita):**

- An ad hoc group service in the runtime: the net check dialog in ad hoc mode joins the game's group name; copies on
  the same network announce themselves and find each other (UDP broadcast on a fixed port, with the group name and the
  game's title id).
- `GetInAddr`: the PC's own network address. `GetPeerList`: the group's members, in the Vita's peer entry layout.
  `GetState`: connected once joined. The registered callback called on join, on a member joining or leaving, and on
  leaving. `Disconnect`: leave the group.
- The P2P socket layer as it is: peers' addresses are real network addresses here.
- Something on screen in the dialog's place: which group you are in and who is there.

**Stage 2, over the internet:** the same group, met through Project Nativ's online overlay (`runtime/net/online`,
`servers/nativ-node`), which already introduces copies and relays when routers block direct links. Peers get virtual
addresses that the P2P layer maps to overlay links.

## Open questions

- **The peer entry layout** (the game zeroes a 0x50-byte and a 0x4b0-byte buffer for it): which fields the game reads,
  probably the address and the nickname shown in the lobby. Reading the code after 0x81b184bc answers it; Vita3K's ad
  hoc support is a second reference.
- **Whether the game waits for callback events** or only polls the peer list.
- **Two copies on one PC** for testing: both want port 3658. Loopback addresses (127.0.0.2, 127.0.0.3) or a port
  setting per copy.
- **Latency over the internet:** the game was made for players in the same room. Stage 2 needs testing on real
  connections.

## Rough size

Stage 1: a few days, most of it the group service, the callback events and testing with two copies. Stage 2: about a
week on top, as the overlay already exists. Both depend on the open questions above.

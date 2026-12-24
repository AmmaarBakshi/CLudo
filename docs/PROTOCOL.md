# Network protocol, version 1

One player hosts; the others connect to that player. There is no server on the
internet, and nothing leaves the local network.

The host owns the game. It rolls the dice, checks every request against the
rules and sends out the results. That also means that players trust their host:
a modified host program could cheat.

The connection is **not encrypted** and there are no accounts. Play on networks
you trust, and do not forward the port to the internet.

## Transport

TCP, port 47650. If that is taken, the host uses the next free port up to 47653
and shows it on the screen.

Every message is a frame:

| Bytes | Meaning |
|---|---|
| 2 | length of the rest, 1 to 256 |
| 1 | message type |
| ... | fields |

Integers are big-endian. Text is one length byte followed by UTF-8. A frame
that does not decode exactly ends the connection.

## Client to host

| Type | Name | Fields |
|---|---|---|
| 1 | HELLO | `"CLUD"`, version, wanted seat or 255, ticket (16 bytes), name |
| 2 | READY | 0 or 1 |
| 3 | ROLL | |
| 4 | MOVE | token |
| 5 | SYNC | |
| 6 | SAY | text |

Requests never name a seat. The host knows which seat belongs to the
connection, so nobody can act for somebody else.

## Host to client

| Type | Name | Fields |
|---|---|---|
| 16 | WELCOME | seat, ticket (16 bytes), lobby |
| 17 | REFUSE | reason as text; the connection ends |
| 18 | LOBBY | lobby |
| 19 | START | full game state |
| 20 | ROLL | seat, die, state hash |
| 21 | MOVE | seat, token, state hash |
| 22 | SYNC | full game state |
| 23 | END | back to the lobby |
| 24 | CHAT | seat, text |

A client applies ROLL and MOVE to its own copy of the rules engine and compares
the hash. If it differs, the client sends SYNC and receives the full state.

## Both ways

| Type | Name | Fields |
|---|---|---|
| 32 | PING | stamp |
| 33 | PONG | the same stamp |
| 34 | BYE | reason as text, may be empty |

Both sides ping every 2 seconds. A connection that stays silent for 8 seconds
counts as lost.

## Coming back

WELCOME contains a random ticket. If the connection breaks during a game, the
seat is kept and a bot plays for it. A client that says HELLO with the ticket
gets the seat back and receives START with the current state.

This is only for connections that broke. After REFUSE or BYE the other side
meant to end it, so the client shows the reason and does not try again.

## Finding games

Every second, a searching client sends a 64-byte UDP packet to ports 47650 to
47653 at the broadcast address of every network interface:

`"CLUD"`, `'?'`, version, nonce (4 bytes), padding

A host answers directly to the sender:

`"CLUD"`, `'!'`, version, nonce, host id (4 bytes), playing, players, seats,
room name, host name

The answer is never larger than the question, so a host cannot be used to
amplify traffic. The nonce keeps old or forged answers out. Clients need no
firewall rule, because hosts only ever answer.

## Limits

| | |
|---|---|
| Time to send HELLO | 5 s |
| Time for a client to get in | 6 s |
| Connections without a seat | 8 |
| Chat | 5 messages at once, then one every 1.5 s |

## Compatibility

The start of HELLO (type, magic, version), all of REFUSE and both discovery
packets keep their layout forever, so that different versions can tell each
other why they cannot play together. Anything else may change with a new
version number.

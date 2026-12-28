# The radio's protocol over TCP/IP

This is how a program talks to a zbitx or an sbitx running zbitxre: the window on
the radio's own screen, a program on another computer, and, when it is built, the
service at my.sbitx.net that lets an owner reach their radio from anywhere.

The first part is the radio's own protocol. `server.c` serves it and its header
is the fuller account; where the two differ, `server.c` is right and this file
is to be corrected. The second and third parts are what is added to cross the
internet: how each end proves who it is, and how a client is brought to its
radio. `accounts/remote.py` is the service's end of that,
`clients/remote/zbitx_remote.c` the radio's, and `clients/gtk/zbitx_gui.c` and
`accounts/remote_client.py` are clients; where this file and they differ, they
are right.

## The connection

The radio listens on TCP port 8081. A client connects and the two talk in lines
of text, each ending in a newline. It can be tried by hand:

    nc sbitx.local 8081

At most eight clients are connected at once; one more is turned away. Nothing is
polled: a client that says nothing is sent only what changes.

Today anyone who can reach the port is a client. There is no authentication.

## Controls

Everything the radio can be set to is a control with a name: `FREQ`, `MODE`,
`AUDIO`, `WPM`, `MYCALLSIGN` and the rest. `control.c` keeps the table.

**On connecting**, a client is sent every control's value, a line each:

    FREQ 7074000
    MODE USB
    AUDIO 80

A client that sends `?` alone on a line is sent them all again.

**A client sets** a control by its name and the new value:

    FREQ 7074000
    BAND 20M
    MODE CW

**The radio tells.** When a control changes, whoever changed it, the radio sends
the new value to every client except the one that changed it, which knows
already. The one that asked is told only if the radio took a value other than
the one asked for, a number snapped to its step. A change that moves other
controls, a band moving the frequency and the mode, is told to everyone.

Two rules keep a change from going round in a loop. A value the control already
has changes nothing and is told to nobody. And a client never sends a change
because it was told one: it shows it, and that is all.

**A line the radio will not take** is answered, to that client alone:

    ERROR FREQ a number from 500000 to 30000000

**The schema.** A client that sends `schema` is sent the table of controls, so
that it can build itself without knowing beforehand what this radio has:

    CONTROL RADIO FREQ number 500000 30000000 1
    CONTROL RADIO MODE choice USB/LSB/CW/CWR/AM/FT8/JTTY/2TONE/RADE1/RADE2/VOIP
    CONTROL CW WPM number 5 50 1
    CONTROL CW MACRO action CQ/RST/End
    CONTROL STATION MYCALLSIGN text
    CONTROL END

Each line is the control's group, its name and its kind, and then for a number
its least, its greatest and its step, and for a choice or an action its choices
with a stroke between them. A control's group says where it belongs: `RADIO` for
the radio as a whole, a mode's name for that mode's own, `STATION` for the
callsign and grid, `METER` for what is measured. An **action** has no value: it
is something done each time it is set, as `MACRO CQ` sends that macro.
An action
with no choices takes what it is given and says itself whether that will do.

**CW keyed on a client.** `CW_KEY` is such an action, for a client with a keyer
of its own, as a telephone's screen has: it is sent each character as it is
keyed, as dots and dashes, and after them the milliseconds the key was up
before the character began, if that is known:

    CW_KEY -.-
    CW_KEY --.- 180

One to twelve dots and dashes. The radio, in CW, sends the character at `WPM`,
evenly made, beginning when its own key has been up for as long as the client's
was, and never sooner than three dots after the character before; so the
spacing is the operator's and the making is the radio's. A character that comes
too late for that is sent as soon as it comes. `CW_DO ESC` drops what is
waiting, as it does a macro's text.

**CW typed on a client.** `CW_TEXT` is another: what is typed on a client's
keyboard, a character as it is struck or several together, sent in CW after
whatever typed text is already waiting:

    CW_TEXT c
    CW_TEXT de_vu2ese

`_` is a space as well as a space is, since a space alone at a line's end is
lost on the way. A character with no code in Morse is passed over.

**A macro gives way to the operator.** While a macro is being sent or waiting
to be, `CW_TEXT` or `CW_KEY` drops it, and all that waited with it, and what
was typed or keyed is sent in its place; as a touch of the radio's own paddle
drops it.

## What the radio sends besides controls

**The spectrum.** After `spectrum on`, ten times a second, until `spectrum off`:

    SPECTRUM 25031 1c1d1f2a...

The number is how many Hz the line spans, the tuned frequency in its middle.
Then a strength for each point from the lowest frequency up, two hex digits
each, in dB with 30 added. There are 534 points.

**The modulation.** While the radio transmits there is no spectrum, and in its
place, as often, comes the envelope of what is being sent:

    MODULATION 00030a1f...

400 points, two hex digits each, a fifth of a second.

**Messages copied off the air.** After `messages on`, each FT8 message as it is
copied, beginning with what the radio still has from before, until
`messages off`:

    MESSAGE 043015|-12|1797|CQ VU2ESE MK97

The fields are the time it was sent in UTC, its strength in dB or `TX` for one
of ours, its pitch in Hz and its text. A client answers a message by sending
its line back after the word `answer`.

**CW read off the air**, a few characters at a time:

    CW CQ CQ DE VU

**JTTY read off the air.** In JTTY the passband from 200 to 3200 Hz is cut into
24 bins of 125 Hz, and what has been read in each is kept. A bin goes to every
client when it changes, all of what is kept of it and not only what is new: the
bin, counted from 0 at the bottom, the pitch in Hz of what was last heard in it,
which is where its lowest tone is, as WSJT-X gives a signal's frequency, and its
newest 80 characters. ` | ` is the end of a message, what the radio sent itself
is in small letters, and `(stopped)` follows a message stopped before it had
all gone:

    JTTY_BIN 10 1507 cq vu2ese | RAN ALL NIGHT ON BAND NOISE - NO FALSE DECODES! |

A client that has just connected sends `jtty`, and is sent every bin that has
something in it. What is sent is a line at a time, `JTTY_TEXT`, an action that
takes a control's value of text, 63 characters; a longer line is sent in pieces.
Or it is typed live, as the window's KBD does with PLAY on: `JTTY_LIVE` gives the
characters as they are struck, `~` for a space, and the first begins an over; the
radio sends whole words as they are finished, a filler frame between them when
the typing is behind, and ends the message and goes back to receive when the
typing has stopped for a few seconds. As it takes the characters it says so, to
every client, so that a client's box holds only what has still to go:

    JTTY_LIVE C
    JTTY_SENT CQ~CQ

`JTTY_DO RUBOUT` takes back the last character typed live, if it has not gone.
`JTTY_DO ESC` stops what is being sent and drops what waits. `JTTY_RX` is the
pitch of the station being chatted with, and `JTTY_TX`, where the radio sends,
follows it unless `JTTY_SPLIT` is `ON`. `modems/modem_jtty.c` says more.

**Remarks.** `SAY` is a remark, `WARN` one the operator has to act on, and
`QSO` how the FT8 contact under way stands, empty when it ends:

    SAY that message cannot be answered
    WARN MYGRID is not set: enter it in SET
    QSO VU2XZ > -19 > R-14 > RR73

None of these is kept: a client that connects later is not told what was said
before.

## The logbook

`log` asks for the newest entries, a hundred at most, the newest first; with
the beginning of a callsign after it, only the stations whose callsign begins
so. First a line that says how many are coming and what was searched for, then
an entry to a line:

    log VU2
    LOG_LIST 2 VU2
    LOG 972|2026-04-08|04:45|7130|LSB|VU2XZ|59|59|Ravi
    LOG 961|2026-04-02|14:10|14074|FT8|VU2ESE|-14 MK97|-09 MK81|

The fields are the entry's number, the date and time in UTC, the frequency in
kHz, the mode, the station, what was sent and received, and the operator's
name, which a radio with older software does not send. From then on the
client is sent the list of its search afresh whenever the logbook changes.

An entry is deleted by its number, with the search it is to answer with:

    logdel 972 VU2

An entry is read by its number, a line to a field, the empty ones too:

    logget 972
    LOG_FIELD 972 DATE 2026-04-08
    LOG_FIELD 972 TIME 0445
    ...
    LOG_FIELD 972 COMMENT
    LOG_FIELD_END 972

The fields are `DATE`, `TIME`, `FREQ` (in kHz), `MODE`, `CALL`, `SENT`, `NR`,
`RECV`, `EXCH`, `GRID`, `STATE`, `QTH`, `NAME` and `COMMENT`. The last five are
the station's details, 63 characters at most; the others hold 15. A comment that
another program made longer is read cut to 63. A client waits for one entry
before it asks for the next: if it does not, it may be sent only the last.

An entry is edited a field to a line, and the fields are written together, or
none of them:

    logset 972 NAME Hiram
    logset 972 QTH Newington
    logsave 972
    LOG_SAVED 972

This is refused unless the control `LOG_EDIT` is `ON`. It is `OFF` whenever the
radio starts. If any `logset` was refused, `logsave` is too, and all the fields
are to be sent again. A refusal is an `ERROR` line: `ERROR logset the time is to
be as 0445`. `logdel` does not need `LOG_EDIT`.

A client that can look stations up fills in what FT8 logged:

    logwants
    LOG_WANT 973 W1AW FN31
    logfill 973 NAME Hiram
    logdone 973

`logwants` is answered with each FT8 entry that has not been looked up, the
oldest first: its number, the callsign, and the grid heard, if there was one.
From then on the client is told of each as it is logged. `logfill` writes one of
the five details, and only where there is none; one that is there is left, and
that is no error. `logdone` says that the entry has been looked up, whatever was
found, and after it `logfill` is refused. Entries from before the radio had
these requests are not asked for. None of this needs `LOG_EDIT`.

An entry is written with the controls of the group `LOGGER`: `CALL`, `SENT`,
`RECV`, `EXCH` and `NR` are set as any text is, `LOGGER SAVE` logs the entry
and `LOGGER WIPE` clears them. The details, which are not needed, are `LOG_GRID`,
`LOG_STATE`, `LOG_QTH`, `LOG_NAME` and `LOG_COMMENT`.

## The time

`time` is answered with the radio's time in UTC as seconds since 1970, or 0
while the radio does not know the time:

    TIME 1791397105

## A client that is slow

The radio sends a client what is, not what happened. A control that changed a
hundred times while a client stalled is sent once, with its last value. A line
of the spectrum goes to a client only when nothing sent before is still
waiting, so a slow client misses lines and the one it gets is the newest.
Messages and log entries are not state and none is left out.

---

# Authentication

## What it is for

The protocol is carried across the internet, between an owner's client and
their radio by way of my.sbitx.net. Each end must then prove who it is, and the
proof must not be something that a listener on the way can use again. A
password or a key sent down the connection would be exactly that. So the proof
is an answer to a challenge.

## A radio's cookie, and the owner's password

An owner has up to five radios at my.sbitx.net. Each has a name the owner gave
it, and is known by the callsign with that after it: `vu2ese-home`,
`vu2ese-zbitx`. Two secrets sign in to the service.

**The cookie** is the radio's own. The radio makes it, the first time remote
access is turned on, and shows it among its settings. The owner, signed in at
the website, adds a radio by giving it a name and typing the cookie, shown as
RADIO_KEY, the first of the radio's CONNECTIONS; a new owner does it on the
registration form itself, and the radio is added when the mailed link is
followed. Nothing is typed on the radio, and no file on it is edited: the
author's design, a zbitx having no keyboard. The radio answers the service's
challenge with the cookie from then on. It is twelve letters written in fours,
`abcd-jklm-wxyz`. No two radios at my.sbitx.net may have the same cookie: one
already in use is refused, and the owner makes the radio a new one, NEW KEY
on a tap of RADIO_KEY.

**The owner's password**, the account's, the one the website is signed in
with, is what a client on another computer answers with, the window started
as `zbitx_gui remote vu2ese-home` among them. Until 2026-10-16 each radio had a
client password of its own for that, twelve letters the website made; the
author found it, beside the cookie, confusing, and had it taken out. A laptop
that is lost is shut out by changing the account's password.

my.sbitx.net keeps the cookie as it is, since it has to work out the same
answer to its challenge, and of the password, besides the hash the website
checks it by, its stretch, below, which is what a client's answer is made
with. A client keeps the stretch too, and not the password, in
`~/.config/zbitx/<callsign>.key`. Whoever read the service's database could
answer as the radios and their owners' clients, but would not have the
passwords. An account from before there was a stretch has none until its owner
next signs in at the website.

## Stretching

Twelve letters, or a password, are few enough to find by trying, for someone
who overheard a challenge and its answer and can check each guess against
them. So the secret is not the key of the proof. The key is what PBKDF2, with
HMAC-SHA256 and 50,000 rounds, makes of it, with the salt `zbitx-1 ` followed
by the owner's callsign in small letters; the result is used as the 64 hex
digits it is written in. A cookie is stretched as twelve small letters without
the strokes, a password as it was typed. Each guess then costs 50,000 times
what it would.

## The handshake

The service speaks first, with a challenge: 32 hex digits it has never used
before.

    CHALLENGE 5f1c0a... 2                           the service
    AUTH radio VU2ESE <nonce> <proof>               a radio's daemon, or
    AUTH client vu2ese-home <nonce> <proof>         a client
    WELCOME vu2ese-home <proof>                     the service

The one connecting makes a nonce of its own, 32 hex digits. Its proof is

    HMAC-SHA256(key, "zbitx-auth-1 radio VU2ESE <challenge> <nonce>")
    HMAC-SHA256(key, "zbitx-auth-1 client vu2ese-home <challenge> <nonce>")

in hex, the key being the stretched cookie or the stretched password,
and the name in it being the name exactly as it was sent. The service's proof
is the same with `server` in place of `radio` or `client`, and shows that the
service has the secret too, so that nobody is talking to an impostor.

A radio says only whose it is, by the callsign set on it. It does not know the
name it was given on the website. The service tries the cookie of each of that
callsign's radios, five at most, and the one that made the proof is the radio;
`WELCOME` says its name.

The `2` after the challenge is the protocol's number, below; it is not part
of what is signed.

A wBitx with no account yet signs in as a guest, `AUTH guest`, by a key it
makes of its cookie; "A wBitx as a guest", below, says how.

A wrong proof, and the connection is closed with `ERROR AUTH` and a reason. A
radio that has not been added at the website is refused in just this way, and
goes on showing its cookie and asking, every quarter of a minute, until it is
added. An address that sends a hundred wrong proofs in a quarter of an hour is
turned away for the rest of it.

## The protocol's number

The author's of 5 December 2026: each end says the number of the protocol
it speaks, and each uses the lower of the two. 1 is all that came before
that day, and is what an end that says no number speaks. 2 adds the wBitx's
guest, `visible`, `PRESENT`, `WATCH` and `ONLINE`, and a line the service
does not know answered and not closed, all below.

The service says its number after the challenge, `CHALLENGE <32 hex> 2`. A
radio says its own, and its firmware's, among the words of `ALLOWS`:

    ALLOWS voip text gsm visible proto=2 fw=1796236975

The service notes the firmware once a connection. To a radio of 1 it says
nothing unasked that 2 brings: `PRESENT` and `ONLINE` are pushed to radios
of 2 alone, though a radio of 1 that sends `WATCH` is answered. A window
of before that signs all after `CHALLENGE`, the number with it, is let in,
and answered in the same words.

## Where it is asked for

Only on the internet side. The author's ruling: the home network stays as it
is, and what is guarded is what crosses the internet.

| Connection | Who challenges | What answers |
|---|---|---|
| the radio's side to my.sbitx.net | the service | the radio's cookie |
| a client to my.sbitx.net | the service | the owner's password, stretched |
| a client straight to a radio on the home network | nobody | nothing |
| a program on the radio itself, to the radio | nobody | nothing |

So the radio's own server, `server.c` on port 8081, is not changed by any of
this. The challenge is spoken by my.sbitx.net and answered by whoever connects
to it.

## What the challenge does not do, and why that is accepted

It proves who is at each end when the connection opens. It does not hide what
is then sent, and it does not stop someone who sits on the path between the two
from putting a line of their own into a connection that is already open.

The author's ruling: these connections are **not inside TLS**. Amateur radio
communications are to be unencrypted by law, and what is wanted here is only
to be sure who is accessing the radio. So what passes between a client, the
service and a radio is plain text that anyone on the way can read.

The website is another matter and is served over HTTPS: the account's password
is typed there, and so is a radio's cookie when the radio is added.

---

# Reaching a radio through my.sbitx.net

The service listens on TCP port 8081, as a radio does.

A radio at home is behind a router and cannot be connected to from outside. So
something on the radio connects out to my.sbitx.net, and nothing is changed on
the owner's router.

## The daemon on the radio

That something is not the radio program. `sdr` is a server and stays one. A
small program of its own, written in C, runs beside it on the radio:
`clients/remote/zbitx_remote.c`. To `sdr` it is one more client on 127.0.0.1;
to my.sbitx.net it is the radio. It makes and keeps the radio's cookie and
answers the challenge. Whatever goes wrong with it or with the internet, the
radio program is not touched.

## It is the owner's to switch on and off

The author's ruling. The radio has two controls in a group of their own,
`CONNECTIONS`, each `OFF` or `ON`, and off until the owner turns it on:
`REMOTE`, whether the radio may be worked from afar, and `STREAMING`, whether
anyone may listen to it and see what it copies in FT8. They are set at the
radio and nowhere else: a client that reaches the radio through my.sbitx.net
does not offer them. With both off the daemon holds no connection to anything
outside the radio. With either on it is on line, and tells the service which
on the connection it keeps, when it comes and whenever one changes:

    ALLOWS remote streaming
    ALLOWS streaming
    ALLOWS remote

A radio that does not allow remote is worked by nobody: its owner's page is
told `! closed`, a client `ERROR connect`, and whoever was working it is let
go. One that does not allow streaming is listened to by its owner alone,
signed in, who has to hear it to work it; anyone else is told `closed`. It is
shown on the globe, grey, and what it copies in FT8 is not sent.

To shut somebody out who has got in, the owner changes the account's password.
Whoever is in by it is let go within half a minute.

Two more switches are in `CONNECTIONS`, which have nothing to do with
my.sbitx.net and work with the first two off. The daemon sees to them as well,
and says what came of each in a control of its own:

    BLUETOOTH    BLUETOOTH_STATUS     the radio's sound in a paired earphone
    CAT          CAT_STATUS           other programs set the frequency and the
                                      mode and key the radio, through Hamlib's
                                      "NET rigctl"; the status is the address
                                      and port to give them, 192.168.1.82:4532

The daemon also always gives other programs on the radio two sound devices,
to hear the receiver by and to send by, and says their names, or why they are
not there, in `SOUND_CARD_STATUS`. It was a switch, `SOUND_CARD`, until the
author ruled it should always be on.

`clients/remote/zbitx_remote.c` and `clients/remote/cat.c` say how each is done.

What the daemon has to say it says in another control, `REMOTE_STATUS`:

    OFF
    SET MYCALLSIGN FIRST          the radio has no callsign to say whose it is
    CONNECTING
    COOKIE abcd-jklm-wxyz         the website does not know this radio: add it
                                  there, with this cookie
    ONLINE vu2ese-home
    NO ANSWER FROM SERVER

`sdr` keeps the three controls and does nothing with them.

## Nothing is sent that nobody asked for

While remote access is on and nobody is using it, the daemon holds one
connection to my.sbitx.net and says nothing on it, beyond a word a minute to
show that it is still there. That connection is how the service knows the
radio can be reached, and how it tells the daemon that somebody wants it. No
spectrum, no controls and no log go down it.

When the owner's client asks my.sbitx.net for the radio, the service tells the
daemon, and the daemon then opens two connections for that client alone: one
to my.sbitx.net and one to `sdr`, and passes each byte from the one to the
other. The client is then talking the protocol above to its radio, and is sent
what any client is sent and no more: the spectrum only if it asks for it. When
the client goes, both connections are closed.

The backup of the settings and the copy of the logbook are taken the same way
and are not kept up continuously: the service asks the daemon for a
connection, reads the controls' values and the log's entries as a client
would, and closes it. That is done when the radio comes on line.

## What is said, after the handshake

**The daemon, on the connection it keeps.** It says what the connection is, and
then nothing but a word a minute:

    radio                      the daemon
    OK                         the service
    GRID MK97fk                the daemon: the grid locator set on the radio
    PING                       the daemon, each minute
    PONG                       the service

`GRID` is said once the connection is made and again whenever the radio's
`MYGRID` is changed; with no grid set it is said with nothing after it. The
service keeps it with the radio. It is the one thing of the radio's that is
told unasked, the author having asked that the grid reach the service along
with the callsign.

When somebody wants the radio, the service says so on that connection:

    SESSION 9c41e0...          the service

**The daemon, for that visitor.** It connects again, answers a challenge again,
and names the session:

    session 9c41e0...          the daemon
    OK                         the service

Every byte after that `OK` is passed between this connection and the visitor,
and the daemon passes it between this connection and one it has made to the
radio program. A session nobody is waiting for is refused.

**A client.** It named its radio in the handshake, and has nothing more to
say. When the radio's daemon has answered, the service says

    CONNECTED vu2ese-home

and the client is from then on talking to its radio in the radio's own
protocol, the first part of this file, beginning with every control's value,
as if it had just connected to the radio itself. A radio that is not on line,
or does not answer within ten seconds, is an `ERROR connect` with the reason.

One client works a radio at a time. A second that asks for a radio while
another is on it is sent `ERROR connect that radio is being worked by another
client`. Any number may listen to it.

## The radio's sound

**On the radio.** The radio program sends what its speaker plays out on the
radio itself, always, as RTP: 16-bit samples, the more significant byte first,
48000 a second, one channel, 960 samples and twenty milliseconds to a packet,
fifty packets a second. RTP has no number of its own for that, and the payload
type is 96. It goes to the multicast group 239.255.73.88, port 5004, on the
loopback interface with a time to live of 0, so it never leaves the radio.
Any program on the radio may listen; the samples begin after RTP's 12 bytes.
The sound is taken before the sound card's volume, so its level does not
follow the radio's volume control; whoever listens sets their own.
`rtp_audio.c` is this.

It is the sound whole, for programs on the radio that need it so, a digital
mode's among them. Across the internet the sound is the telephone's, mu-law at
8000 samples a second, a twelfth of the bits, and the daemon makes the one of
the other, both ways: `clients/remote/telephone.c`. The radio program sent
mu-law itself until 2026-10-13.

**From the radio to the service.** Only while somebody is listening. The
service says so on the connection the daemon keeps:

    AUDIO ON 3f9a1c2b4d5e6f70 8d2e...       the service: the stream's id, 16 hex
                                            digits, and a nonce, 32
    AUDIO OFF                               the service, when the last listener goes

While the sound is on, the daemon also says where the radio is tuned, in Hz,
and its mode, when the sound begins and when either changes, no oftener than
once a second:

    TUNED 7074000 USB                       the daemon

After `AUDIO ON` the daemon sends each RTP packet it hears to the service by
UDP, to port 8081:

| Bytes | |
|---|---|
| 8 | the stream's id |
| 172 | the RTP packet as it was heard: 12 of header, 160 of sound |
| 8 | a tag |

There is no connection in UDP on which a challenge could have been answered,
so every packet carries its proof. The tag is the first 8 bytes of
HMAC-SHA256 of the 180 bytes before it. Its key is good for this stream alone
and is never sent: it is the 64 hex digits of

    HMAC-SHA256(the radio's stretched cookie, "zbitx-audio-1 <nonce>")

The service drops a packet whose id is no stream's, whose tag is wrong, or
whose RTP sequence number is not ahead of the last it took. Nothing is looked
up anywhere for a packet but in the service's own memory.

**To those listening.** The service passes each packet's 160 bytes of sound to
everyone listening to that radio. A listener that falls behind misses packets;
none is queued for it.

A web browser listens over a WebSocket, a browser having no UDP:
`wss://my.sbitx.net/listen?radio=<the radio's number>`, from the website's
globe, `https://my.sbitx.net/map`, which shows the radios that are on line and
gives each one's number. Anyone may listen, signed in or not: the author's
ruling, a radio's transmissions and receptions being public anyway. Each binary
message is one packet's 160 bytes of mu-law; a text message, `online` or
`offline`, says whether the radio is there, `tuned 7074000 USB` where it is
tuned and in what mode, whenever that changes, and `full` that a hundred are
listening to it already, or six from the one address. This stretch is inside
the website's HTTPS.

A client that takes the sound by UDP, as the window is to, is not built yet:
both it and the radio are behind routers, and it has to send to the service
first for there to be a way back to it.

A text message `lost 2` says that so many packets did not come before the
next that did, so that a player can cover the gap.

## What a radio copies in FT8

The author's ruling: every message a radio copies in FT8 is sent to the
service and kept there, all of them, apart from the accounts, and is public,
as what the radio plays is. The daemon asks the radio program for its
messages, `messages on`, as a client that shows them does, and for as long as
it is on line sends each one on the connection it keeps, with where the dial
is before it:

    DECODE 14074000 043015|-12|1797|CQ VU2ESE MK97

The service keeps the radio's number, when it was told, the dial, and the
message's own time, strength, pitch and text; a message a radio has said
already is not kept again. Anyone may read what a radio that is on the globe
has copied in the last quarter of an hour, or since a message they have:

    https://my.sbitx.net/decodes.json?radio=1
    https://my.sbitx.net/decodes.json?radio=1&after=5012

which answers a list, oldest first, of `id`, `heard` (seconds since 1970),
`hz`, `sent`, `strength` (null for one the radio sent itself), `pitch` and
`text`. The globe shows it in a box beside the radio that is chosen.

## Speech to transmit

The same path, the other way: the author's design. Whoever works the radio
from afar speaks, and the radio sends it.

**Into the radio program.** Speech to transmit is sent to the radio program as
RTP, by UDP, to port 5006 on the radio itself, `127.0.0.1`, and nowhere else:
the same RTP the radio's sound is, payload type 96, 960 16-bit samples to a
packet, with a label of eleven bytes before it: one for the kind of sound, 1
for speech from the owner working the radio from afar, 2 for sound from
another program on the radio, 3 for someone speaking over the internet, which
is to be heard and not transmitted, see VoIP below; and ten for the
callsign of whoever is speaking, with noughts after it. Any program on the radio may send it; the daemon does. While the radio
is sending, speech that comes takes the microphone's place, from its first
sample until that transmission ends, and a gap in it is silence, not the
microphone. Speech that comes while the radio is receiving is thrown away.
`MIC` sets its level, as it does the microphone's. Nothing in the speech says
when to send: that is `TX`, as ever.

**From the service to the daemon.** By UDP, to the address the radio's sound
is coming from, which is the one way in through the owner's router, and so
only while there is a stream. A packet is made as the sound's are:

    8 bytes     the stream's id
    172 bytes   an RTP packet, 160 bytes of mu-law after 12 of header
    8 bytes     the tag

The tag is made the same way with a key of its own,

    HMAC-SHA256(the radio's stretched cookie, "zbitx-speech-1 <nonce>")

the nonce being the stream's, from `AUDIO ON`. A packet of the radio's sound
therefore cannot be sent back as speech. The service numbers the packets one
after another for as long as the stream lasts, and the daemon drops one whose
id or tag is wrong or whose number is not ahead of the last it took, which
stops a packet that somebody kept from being sent again.

**From the owner to the service.** The owner's page sends each 160 bytes of
mu-law as a binary message on the WebSocket it works the radio by,
`wss://my.sbitx.net/work?radio=<number>`, which is the owner's alone. A binary
message of any other length is dropped.

## VoIP: the repeater

The author's design: the dial is the room. A radio whose owner has `VOIP`
`ONLINE`, among its `CONNECTIONS`, is in the channel of its dial, the
frequency rounded to the nearest kilohertz. Whoever speaks there is heard in
every other radio in the channel, in place of its receiver, in any mode, while
it receives; a program decoding the radio's sound, WSJT-X or fldigi, then
has the speech in place of the band until it stops. The owner speaks by putting the radio in the mode `VOIP`
and pressing the PTT, which in that mode sets `VOIP_TX` and not `TX`: the mode
has no transmitter, and the radio program refuses `TX ON` in it. One who
begins to speak while another speaks breaks in and takes the channel; there
is no other gate, no wait after an over and no limit to one. `VOIP` is kept from one start
to the next. `accounts/voip.py` says what the service does and why;
`modems/modem_voip.c` and `rtp_voip.c` what the radio does.

**On the connection the daemon keeps.** `ALLOWS` has `voip` among its words
while `VOIP` is online, and the daemon is on line for it as for the other two.
The service answers with a stream:

    VOIP STREAM 3f9a1c2b4d5e6f70 8d2e...    the stream's id, 16 hex digits,
                                            and a nonce, 32
    VOIP ROOM 7074 3                        the radio's channel, in kHz, and
                                            how many radios are in it
    VOIP BUSY VU3XYZ                        the owner's speech was not passed:
                                            VU3XYZ broke in, or why, channel
                                            full, service full

How many are in a channel is all that is said of them: the author's rule,
"that's the nature of ham radio: you have no idea who is listening". The
radio shows the two in `VOIP_STATUS`, `7074 KHZ, 3 HERE` or `BUSY VU3XYZ`.

**The packet, by UDP, both ways**, 196 bytes, to the service's port, the
same number as its TCP port:

    8 bytes     the stream's id
    1 byte      kind: 0 where the radio is tuned, 3 speech
    1 byte      codec: 0, mu-law at 8000 a second, 20 ms
    10 bytes    callsign, with noughts after it
    4 bytes     the dial's frequency in Hz, the more significant byte first
    4 bytes     the packet's number, likewise
    160 bytes   sound
    8 bytes     the tag

The tag is the first eight bytes of HMAC-SHA256 of all before it, with the
key

    HMAC-SHA256(the radio's stretched cookie, "zbitx-voip-up-1 <nonce>")

for what the radio sends, and `zbitx-voip-down-1` for what it is sent. The
daemon sends a packet of kind 0 every fifteen seconds and within a second of
the dial moving to another kilohertz: it puts the radio in its channel and
keeps the way back through the owner's router open. It leaves the callsign
empty; the service writes in the speaker's, from the account the radio
belongs to, and never takes the radio's word for it.

**More rooms to listen to.** A packet of kind 0 has no sound, so a radio
may put there the frequencies it listens to besides its dial, three at
most, each in four bytes, the more significant first, in Hz, and noughts
after; all noughts, as the daemon sends, is none. The radio is then in
each of those channels as in its dial's: it hears whoever speaks there,
is counted in their `VOIP ROOM`, and is sent their text, but speaks only
on its dial's. A packet it is sent says the speaker's frequency, so it
knows which room it came from; two rooms speaking at once both come. Being
in the packet sent every fifteen seconds, the list is had again after the
service restarts. The author's design of 2 December 2026, for the
wifitalkie's F1, F2 and F3.

**GSM, for mobile data.** The author's design of 2 December 2026. A radio
that says `gsm` among what it allows, `ALLOWS voip text gsm`, may send its
speech as GSM 06.10, codec 1, ten frames of 33 bytes, 200 ms, to a packet:

    8 bytes     the stream's id
    1 byte      kind: 3 speech
    1 byte      codec: 1, GSM 06.10, ten frames of 20 ms
    10 bytes    callsign, with noughts after it
    4 bytes     the frequency, as above
    4 bytes     the packet's number, as above
    330 bytes   ten frames, each the 33 bytes of GSM 06.10's own packing
    8 bytes     the tag, as above

366 bytes in all, five a second, about 15 kbit/s, where µ-law is 78: a
radio on mobile data can keep up. It costs 200 ms more in the talkie and
a little more queue in the listener. The service sends a GSM packet as it
came to each radio in the room that allows `gsm`, and to each that does
not, the sBitx's daemon and the radios of before, decodes it and sends
the ten frames as ten packets of µ-law; a µ-law speaker is sent as µ-law
to all, a radio that allows `gsm` playing both. The throttle and the
counts are in frames of 20 ms, so a GSM packet is ten of them; a receipt
counts frames heard, as it counted packets, fifty a second. The service
decodes with libgsm (`accounts/gsm.py`). The sBitx's daemon may carry GSM
itself in a later release, encoding and decoding at its link to the
service while the radio program goes on with mu-law; it then says `gsm`
and is sent GSM, and the service's decoding is left for the radios of
before.

**Private speech, planned and not yet built.** The top bit of the codec
byte, `0x80`, says the sound is encrypted: codec `0x81` is private GSM. It
is inside the tag, so the service cannot change it unseen. Its packet is
382 bytes, the sound field 346:

    8 bytes     the speaker's own nonce: four random at the over's start,
                four counted up, as the service numbers packets afresh
    330 bytes   the ten frames, encrypted, AES-128 in counter mode
    8 bytes     the seal: HMAC-SHA256, its first eight bytes, of the codec,
                the frequency, the nonce and the frames encrypted

The keys come from a passphrase that each talkie keeps against a callsign
or a frequency, never sent and never known to the service. A call is
sealed with the passphrase kept against the callsign called, and opened
with the one kept against the speaker's; a room's with the one kept
against its frequency. So two groups or more may speak privately in one
room, each hearing only its own: a packet whose seal is wrong for the
passphrase held, or for which none is held, is dropped unheard. The
service passes a private packet on unopened, and only to radios that say
`private` among what they allow, the wifitalkies; it never decodes one, so
an sBitx, whose speech may go on the air where encryption is not allowed,
and the website, are never sent one, even an sBitx that takes GSM.
How each key is made from the passphrase is to be settled when it is built.

**A call by callsign.** A frequency from 2^32 less 37^6 (1.729 GHz) up is not
a frequency but a callsign of up to six letters and figures, read as a number
in base 37: a blank 0, the figures 1 to 10, the letters 11 to 36. Speech so
addressed goes to the radios of the account with that callsign alone,
wherever they are tuned; one to an account with no radio online is told
`VOIP BUSY <callsign> OFF`. `accounts/voip.py` has the reckoning; the
wifitalkie sends a contact's speech so.

**A receipt**, 44 bytes, so that a speaker knows it is heard. A wifitalkie
listening sends one to the speaker's callsign, as a call, every two seconds
of an over and as it ends; the service sends it on to that account's radios
alone, the listener's callsign written in:

    8 bytes     the stream's id
    1 byte      kind: 5, a receipt
    1 byte      codec: 0
    10 bytes    callsign, with noughts after it
    4 bytes     the speaker's callsign as a frequency, as above
    4 bytes     the packet's number, in turn with the radio's others
    2 bytes     speech packets heard in the window
    2 bytes     the window, in milliseconds
    4 bytes     noughts, kept for later
    8 bytes     the tag, as above

A radio that does not know of it never has one: the service sends receipts
only to a callsign's radios, and the daemon drops a packet of any length but
196.

**What keeps the repeater from being used against anyone.** The author asked
that it throttle and be sure of who is speaking, since a repeater sends many
packets for each it is sent. Nothing is ever sent back to where a packet came
from: a packet whose tag is wrong is answered by nothing, and speech goes
only to radios on line, at the address their own tagged packets come from.
A radio may send 50 packets a second, with a little more allowed for the
internet's unevenness; a channel holds 50 radios; and all channels together are sent no more than the service's ceiling,
`voip_packets_a_second` in its settings, 2500, enough for one full channel
(49 listeners at 50 packets a second). Every over is noted, with
its callsign, channel and length.

**On the radio.** The owner's speech goes from the radio program to the
daemon as RTP, the same as the radio's sound, to port 5007 on `127.0.0.1`.
Another's comes back to the radio program's port 5006 under the label of kind
3, with the speaker's callsign, which the radio shows in `VOIP_SPEAKER` while
they speak.

## Text, a word at a time

The author's design of 14 November 2026, for the wifitalkie: text keyed in
Morse, or typed, goes a word at a time, live, to a callsign or a room, and
is heard at the far end as Morse. A radio that takes it says `text` among
what it allows, `ALLOWS voip text`, and is told the service's time, in
seconds since 1970, so that it needs no clock of its own:

    TIME 1763112000

It sends each word on the connection it keeps, and the service passes it to
each radio that takes text and is that callsign, or is in that room, but
the sender, and tells the sender how many had it:

    TEXT VU2XZ 12 HELLO               radio: to a callsign, at 12 WPM
    TEXT 7074 12 HELLO                radio: to the 7074 kHz room
    TEXT VU2ESE VU2XZ 12 HELLO        service: a word, from whom, to what
    TEXT SENT 1                       service: how many had it, 0 none
    ERROR TEXT too fast               service: more than 5 words a second,
                                      past a burst of 20

A word is 1 to 40 printable characters without a space; the speed is 5 to
60. Nothing is kept: one who is not on line misses it, as on the air.

## A new cookie

The author's way of putting right a cookie that has gone where it should not:
a new one is made on the radio and typed into the owner's list at
my.sbitx.net. `NEW_COOKIE`, among the `CONNECTIONS`, takes two taps, `TAP
AGAIN` and then `MAKING`, within five seconds; the daemon makes the cookie,
lets go of the service, and shows it in `REMOTE_STATUS`. Beside the radio on
the website, "new cookie" takes it; the radio keeps its name and its client
password. The service lets go, within twenty seconds, of a radio on line
whose cookie has been changed on the website, or which has been removed
there, or whose owner's account has been suspended.

## A wBitx as a guest

The author's design of 5 December 2026. A new wBitx joins WiFi and is on the
air at once, on the calling frequency, 27185 kHz, with no account and no
callsign. It signs in as a guest, by two names it makes of its cookie, the
twelve small letters stretched for nothing else:

    G, the guest key   HMAC-SHA256(key = the cookie, "zbitx-guest-1"),
                       as 64 hex digits in small letters
    D, the device id   the first 8 hex digits of SHA256 of G, written as
                       its 64 hex digits

The handshake is the radio's, with `guest`, the device id and the callsign
its owner set on it, or `-` for none:

    CHALLENGE 5f1c0a...                                     the service
    AUTH guest 7f3a09c2 VU2ESE <nonce> <proof>              the talkie
    KEY?                                                    the service, only to
                                                            a device it has never seen
    KEY <G>                                                 the talkie, then
    WELCOME VU2ESE? <proof>                                 the service
    radio                                                   the talkie
    OK                                                      the service

The proofs are HMAC-SHA256, keyed with G as its 64 hex digits, of
`zbitx-auth-1 guest <D> <challenge> <nonce>` and `zbitx-auth-1 server <D>
<challenge> <nonce>`. The first time, the service checks that the key it is
sent is the device's, that D is its hash, and keeps it: trust on first use,
a guest having nothing of anyone's to lose. A wrong proof, a key that is not
the device's, or a device customer service has barred, is `ERROR AUTH` and
a reason, a wrong try as a radio's is. At most ten guests are on line from
one address.

**Its name.** A callsign here is 4 to 6 letters and figures with at least
one letter, any word and not only a ham's, and no longer than a call by
callsign carries. The guest has the one it claims unless an account has it,
or another wBitx claimed it and was seen with it in the last thirty days,
and is welcomed by it with a `?` after it, `VU2ESE?`, until it is
registered. With none, or one refused, it is `ANON-` and the first four of
its device id in capitals, `ANON-7F3A`.

**On the line** a guest is a radio like any other: `PING`, `ALLOWS`, `VOIP
STREAM`, `TEXT`, receipts, with its stream's keys made with G in place of the
stretched cookie. In speech packets, receipts, `VOIP BUSY` and `TEXT`, it is
named by its name, `VU2ESE?` or `ANON-7F3A`; it is reached by a call or text
to the callsign it claims, `VU2ESE`, as an account's radios are, and an ANON
cannot be called. Nothing of it is streamed or kept: `streaming` is taken out
of what it allows, its `GRID` is held in memory for the globe and not
written down, its settings are not copied, and no client joins it.

**Registered.** Its owner registers it at `https://wbitx.net/manage/` with
the code its screen shows, which is its cookie, an email address, and a
callsign, or the one it claims as a guest. A link is mailed; followed, a
password is chosen, and the account is made with the talkie as its radio.
The service then says on the guest's line, within twenty seconds, or as
soon as it is on line again,

    REGISTERED VU2ESE                                       the service

and closes it. The talkie keeps the callsign, stretches its cookie with it,
and signs in with `AUTH radio` from then on. One that signs in so and is
refused, removed or given a new cookie elsewhere, goes back to `AUTH guest`.
A guest whose callsign has since become another's account is let go, and
comes back as ANON.

## Seen, and who is there

The author's design of 5 December 2026, for the wBitx. A radio, or a
guest, is **visible** unless it says otherwise. A radio of protocol 2
says it in each `ALLOWS`: `visible` among its words, `ALLOWS voip text gsm
visible proto=2`, or not, when its owner turned it off. The sBitx, the
zBitx and the wBitxs of before, of protocol 1, never say, and are visible.
Being visible is what the lines below tell of. The globe at
`https://wbitx.net/globe/` is of wBitxs alone: guests, and visible radios
of protocol 2.

**Who is in a room.** The author's change of the same day: it is told, not
asked. To a radio of protocol 2, below, the service sends, unasked, a line
for each room it is in, its dial's and those it listens to (F1, F2, F3):
the visible radios there, by the names they are shown by, sorted, thirty at
most, and after them how many more are there that are not named. It is
sent when the radio comes into the room, and again whenever who is there
changes: one comes or goes, turns visible or not, or a guest's name
changes. Within a second of the last for that room it waits out the second
and sends the room as it is then. Once the radio leaves a room nothing
more is sent of it.

    PRESENT 27185 ANON-7F3A VU2ESE VU2ESE? +2       service
    PRESENT 7074 ANON-7F3A                          service: itself alone
    PRESENT 7074 +1                                 service: one, not visible

A radio may still send `PRESENT <kHz>`; it is sent that room's line as a
change would be, and nothing depends on it. One not of a room, 1 to
999999, is answered `ERROR PRESENT expected: PRESENT <kHz>`.

**Who is on line.** A radio names the callsigns it wants to know of,
twenty at most, letters and figures, a `?` after one being let by; they
take the place of those it named before, and `WATCH` alone names none.
Each is answered at once, and again whenever it changes, for as long as
the connection lasts:

    WATCH VU2ESE VU3XYZ                             radio
    ONLINE VU2ESE 1                                 service
    ONLINE VU3XYZ 0                                 service

A callsign is on line, 1, while a radio of that account, or a guest that
claims it, is on line and visible; it goes to 0 when the last of them
goes, or stops being visible.

**The globe.** wbitx.net/globe/ shows how many wBitxs are visible now,
and the towns they are in, each with how many: a talkie is placed by the
grid it says, `GRID`, which a guest may send too and which is then kept
in the service's memory alone, at its square's middle; or else by the town
DB-IP gives for its address. The address is not kept, nor shown; no
callsign is shown.

**A line the service does not know**, from a radio or a guest on the
connection it keeps, is answered with its first word and let pass, so that
a talkie may say what a service of before has not yet learnt without
being cut off; one answer a second at most:

    ERROR UNKNOWN FROB                              service

## Not done yet

The window neither plays the radio's sound nor sends speech yet; both are for
browsers only. The copy of the
logbook is
the newest hundred entries, which is all `log` gives. Files that are not
controls, the radio's calibration in `hw_settings.ini` and the CW macros, are
not backed up; that needs a request for sending a file. And a kept copy of the
settings cannot yet be put back into a radio.

# Mode by mode, and the settings

The list on the right of the main screen changes with the mode: it always
has the radio's own controls, and below them those of the mode in use. The
bottom row changes too. This chapter takes the modes one at a time, then
the logbook, SET and CONNECTIONS. Chapter 4 has every control in full.

Pick a mode with **MODE**: a tap or a press steps it through USB, LSB, CW,
CWR, AM, FT8, 2TONE, RADE1, RADE2 and VOIP. Changing the mode always takes
the radio back to receive first.

## Tuning, in every mode

- **The frequency** is changed by the tuning knob, or by the mouse wheel
  over the frequency, the spectrum or the waterfall. **STEP** sets how far
  a notch goes, and the dial moves onto a multiple of it.
- **VFO** chooses VFO A or B. Each keeps its own frequency. On the panel, a
  press of the knob while the frequency is selected also changes VFO.
- **OFFSET** is NORM, RIT or SPLIT, and is shown in red when it is not NORM.
  At **RIT** tuning moves only the receiver, up to 25 kHz either way, while
  the dial stays. At **SPLIT** the radio receives on VFO A and transmits on
  VFO B. It starts at NORM each time, so the radio never comes up with RIT
  on by surprise.
- **The band buttons** go to where you last were on that band. Tapping the
  band you are on steps through four places it remembers.
- **The spectrum** shows 25, 10, 6 or 2.5 kHz around your frequency; a tap
  on it, or on the waterfall, goes to the next width.

### Noise blanker

**NB**, in the list in every mode, takes out clicks: ignition, arcs on a power
line, an electric fence. At OFF, which is how it starts, the sound is as it always
was. Turn it ON when you hear clicks or a harsh buzz, and OFF again if it makes no
difference.

- It works before the receiver, so the volume no longer drops for a click, the
  spectrum and the S meter are without them too, and FT8 decodes through them.
- It does nothing for steady hiss: that is what **NR** is for. The two go well
  together. Nor does it take out the noise of most switching supplies.
- If a signal is very strong, 50 dB or more over the noise, and sounds rough,
  turn NB OFF.
- What you hear is 2.7 ms later. Your sidetone is not delayed, and what you
  transmit is not touched.

## Voice: USB, LSB and AM

![LSB on the 40 metre net, 7.150 MHz](images/window-lsb.png)

The list has **BW**, the width of what you hear: the low edge stays at
300 Hz and BW moves the top edge, from 300 to 3000 Hz. Under it are
**NR**, the noise reduction, and **NB**, the noise blanker. The bottom row has
**MIC**, the microphone's gain, and **TX** and **RX**.

To talk, hold the microphone's PTT, or tap **TX**; let go, or tap **RX**, to
listen. While the radio transmits, the frequency is shown in red and the
meter shows the power and the SWR.

- **DRIVE** sets the power. The radio scales it for the band, so the same
  DRIVE gives about the same power on every band.
- **MIC** sets how hard your voice drives the transmitter. Raise it until
  the power meter peaks on your speech, and no further.
- **AM** transmits a carrier with both sidebands, out to 3 kHz either side.
  The carrier alone is a quarter of the power at the peaks of full
  modulation, which is as far as MIC can take it.

### Noise reduction

**NR**, in the list in USB, LSB, AM, CW and CWR, turns down the steady hiss
under a voice or CW. At 0 it is off, and the sound is as it always was. Try 6.
Higher numbers take away more: the hiss between overs falls by about 6 dB at
3, 11 dB at 6 and 15 dB at 10. A weak voice is turned down a little as well,
and at 10 it can sound hollow; then turn NR down.

- It works on steady noise. Clicks and ignition noise are for **NB**, the noise
  blanker, and neither removes another station.
- It takes a second or two to learn the noise when it is turned on or the
  mode is changed.
- What you hear is 32 ms later than with NR at 0. Your sidetone is not delayed.
- The S meter, the waterfall and the CW reader work from the signal before NR,
  and are the same at any setting.
- The sound streamed to a phone or a computer is as you hear it, with NR. If a program on a computer decodes signals from the radio's
  sound, set NR to 0. FT8, JTTY, RADE1 and RADE2 in the radio never use it.

## CW and CWR

![CW on 40 metres, with the macros on the bottom row](images/window-cw.png)

CWR is CW received on the other side of the signal, to step away from
interference.

The list has:

- **BW**, the width of the passband, centred on PITCH;
- **NR**, the noise reduction, described under "Noise reduction" above;
- **WPM**, the keyer's speed, 5 to 50 words a minute;
- **PITCH**, the tone you hear a signal at, and your sidetone;
- **NB**, the noise blanker, described under "Noise blanker" above;
- **SIDETONE**, how loud the sidetone is while you send;
- **CW_DELAY**, how long the radio stays in transmit after your last
  element, before it goes back to receive;
- **CW_INPUT**, what is plugged into the key jack: STRAIGHT, IAMBIC
  (iambic A), IAMBICB (iambic B), BUG, or ULTIMATIC.

**Keying.** Plug a straight key or a paddle into the key jack and set
CW_INPUT to match. The radio goes into transmit as you key, and back to
receive CW_DELAY after you stop. You do not touch TX in CW.

**What the radio copies.** CW read off the air is shown on the status line,
the newest at the right. Tune the signal onto the shaded passband and the
radio reads it. It learns the sender's speed from what it hears, within a
span around WPM, so set WPM near the speed you are listening to.

**Macros.** The bottom row has the first six macros: CQ, RST, End, Call,
QRZ and Chkin with the sample file. Tap one to send it. A touch of the
paddle, or a key typed, stops a macro at once. The macros are in the file
`data/cw.mc` on the radio, one to a line:

```
F1 CQ, cq cq cq de {MYCALL} {MYCALL} {MYCALL} ar k
F2 RST, {CALL} de * ur rst {SENTRST} {SENTRST} kn
```

The word before the comma is the button's label. In the text,
`{MYCALL}` (or `*`) is your callsign, `{CALL}` (or `!`) the other station's
from the logbook's CALL field, `{SENTRST}` your report, `{EXCH}` (or `#`) the
exchange, `{GRID}` your grid.

**Typing: KBD.** **KBD** in the left column brings up the keyboard over
the lower part of the screen, with a box above the keys for what is to be
sent. The column, with ESC, and the CW the radio reads off the air stay in
view.

![KBD in the GTK client: a message waiting in the box, ▶ at its right](images/window-kbd.png)

- KBD opens **paused**. What you type waits in the box, so you can make a
  message up while you listen to the band. The rub-out key, or Backspace
  on a keyboard plugged into the radio, takes back the last letter.
- **▶ (PLAY)**, at the right of the box, starts sending. Each letter leaves
  the box as the radio sends it, and what you type while it plays is sent
  as you type it. The button becomes **❚❚ (PAUSE)**.
- **PAUSE** stops sending after the letter under way. What was not sent
  stays in the box for the next PLAY.
- **ESC** in the column stops sending at once, empties the box and pauses.
- **CLOSE** puts the keyboard away.

A keyboard plugged into the radio types into the box while KBD is up, and
sends straight away, as you type, while it is not.

## FT8

![FT8: the messages copied on the left, the passband on the right](images/window-ft8.png)

In FT8 the spectrum and waterfall give way to the **list of messages** the
radio has copied, newest at the bottom: the second each was sent at, its
strength, and its text. Beside it is the graph and waterfall of FT8's part
of the band, with a red line where your own signal will go.

- A station calling **CQ** is in green.
- A message with **your callsign** in it is in yellow, so an answer stands
  out.
- What **your radio sent** is in red.

**Answering a station.** Tap its message to mark it; the list then holds
still. Tap it again, or press the knob, to answer. The radio then carries
the contact through by itself, and logs it at the end. A mark you leave
alone for thirty seconds is taken off.

**Calling CQ.** Tap **CQ** in the left column. **HALT** stops whatever is
being sent and ends the contact without logging it.

**Where you transmit.** Tap a clear place in the graph to move your pitch
there, or set **TX_PITCH**.

The list has:

- **FT8_SIDETONE**, how loud your own transmission is in the speaker;
- **TX_PITCH**, where in the passband you transmit;
- **FT8_AUTO**: ON answers a station that calls you by itself while no
  contact is under way. It starts OFF, so the radio never transmits on its
  own until you say it may;
- **FT8_REPEAT**, how many times a message is sent unanswered before the
  contact is given up;
- **FT8_TX1ST**, which slots your CQ goes in: ON for :00 and :30, OFF for
  :15 and :45.

How you work FT8 is set in SET: **FT8_OPS** is NORMAL, RUNNING (CQ again and
again, and again after each contact) or POUNCING (you only answer the CQs
you mark), and **FT8_REPLY** is what you send at the end, RR73 or RRR.

The radio needs **MYCALLSIGN** set, and the right time, for FT8. Its clock
is set from the network, or from SET on the panel.

## RADE1 and RADE2

RADE is FreeDV's digital voice made with machine learning: speech that
sounds natural down to a low signal to noise ratio. RADE1 is the first
version, RADE2 the second; both ends of a contact must use the same one.

You talk as in USB, with the PTT or **TX** and **RX**, and **MIC** on the
bottom row. The list has **SQUELCH**: ON keeps the speaker silent while no
RADE signal is heard; OFF lets the plain sideband through, which helps when
tuning a station in by ear.

## VOIP

![VOIP: the switch VOIP and BREAK_IN in the list](images/window-voip.png)

VOIP is talking over the internet, through my.sbitx.net, to every radio
tuned to the same kilohertz as yours: **the dial is the room**. The
transmitter is never keyed in VOIP, and the speaker is silent but for
others speaking. Your radio has to be on line (chapter 3).

The list has:

- **VOIP**: ONLINE puts the radio in the room of its dial. It is kept when
  the radio is switched off, so others can reach you while you are away.
- **BREAK_IN**: ON, as it starts, lets speech over VoIP break in on every
  mode, so you hear the room while you listen to the band. OFF keeps it to
  the mode VOIP alone.

To speak, hold the PTT or tap **TX**: it is **blue** in VOIP, not red, as
your speech goes to the internet and not to the antenna. Who is speaking is
shown on the status line, in any mode, while BREAK_IN is ON.

## 2TONE

2TONE sends two steady tones, 700 Hz and 1900 Hz above the dial, for
testing and measuring the transmitter. Use **TX** and **RX**, and a dummy
load.

## The logbook

![The logbook, with made-up entries](images/window-log.png)

**LOG** opens the logbook. The newest entry is at the top.

To log a contact in CW or on the voice, fill in **CALL** (their callsign),
**SENT** and **RECV** (the reports), and if you like **EXCH** (what they
sent you: a serial number, a grid or a name) and **NR** (what you sent).
**SAVE** writes the entry, with the mode, the frequency and the radio's
time. **WIPE** clears the fields. **?** looks up CALL in the logbook, to see
whether you have worked them before.

FT8 logs its contacts by itself.

Tap an entry to select it. Entries can be deleted from the front panel's
LOG screen; the search you made stays as it was.

In CW, the front panel's LOG screen also has the CW macros, to send while
you log, and **STOP**, which stops what is being sent.

![The logbook on the front panel](images/panel-log.png)

## SET

![SET](images/window-set.png)

**SET** opens the station's settings. Rows that open something, a
keyboard, a question or another screen, end in an arrow, **›**; the others
change where they are.

- **MYCALLSIGN** and **MYGRID**, your callsign and locator;
- **WIFI**, the network the radio is on. A press lists the networks it
  hears and joins the one you choose (chapter 1, "Join your WiFi"). In the
  GTK client it is there only on the radio's own screen;
- **UPDATE**, which brings the radio up to the newest zbitxre; see
  chapter 3;
- **FT8_OPS** and **FT8_REPLY**, how FT8 is worked;
- **CONNECTIONS**, the next screen.

The front panel's SET also has **Date/Time**, to give the radio the time
when it has none from the network, the panel's firmware version, and
**BOOTSEL**, which, after asking, makes the panel a USB drive to copy new
firmware onto, with a USB cable in the micro-USB port marked CAT. Updates do not need it: they give the
panel its firmware by themselves.

![SET on the front panel](images/panel-set.png)

![The front panel's WiFi screen: the networks heard, the strongest first](images/panel-wifi.png)

## CONNECTIONS

![CONNECTIONS, with a made-up key](images/window-connections.png)

CONNECTIONS is what the radio has to do with the world outside it:

- **RADIO_KEY**, at the top: the radio's key for my.sbitx.net, twelve
  letters in fours such as `abcd-jklm-wxyz`. You type it at the website
  once, to add the radio. A press asks whether to make a **NEW KEY**, for
  when the old one has gone where it should not; the new key then has to be
  typed in at the website;
- **REMOTE**: ON lets the radio be operated from my.sbitx.net;
- **STREAMING**: ON lets anyone listen to the radio on the map, and see what
  it copies in FT8;
- **BLUETOOTH**: ON plays the radio's sound into a paired Bluetooth
  earphone or speaker;
- **CAT**: ON lets other programs on your network set the frequency and
  mode and key the radio, through Hamlib's NET rigctl.

Under the switches are what the radio has to say of each, which can be read
but not changed: **REMOTE_STATUS** (ONLINE and the radio's name when all is
well), **VOIP_STATUS**, **BLUETOOTH_STATUS**, **SOUND_CARD_STATUS** and
**CAT_STATUS**.

REMOTE and STREAMING start ON on a new radio. CONNECTIONS is set at the
radio only: the remote GTK client and the web page do not show it.

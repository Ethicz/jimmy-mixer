# Controllers

Anything that sends MIDI, OSC, serial lines or game-controller input can drive Jimmy Mixer.
Map each control in **Settings > Hardware controls > Add a control**: touch the control, then pick what it does,
which channels (tick several) and which mixes (tick Me and Stream to move both).

## What works

| Kind | Examples | Setup |
|---|---|---|
| RODECaster Duo / Pro II | Faders, mute buttons | Nothing. Read over USB, read-only. |
| MIDI | Controllers, keyboards, DIY boards set up as USB MIDI (Leonardo, Pro Micro, Teensy) | Nothing. |
| Game controllers | Xbox and PlayStation pads, joysticks, sim-racing button boxes, arcade encoders | Nothing. Works while a game has focus. |
| OSC | TouchOSC, Open Stage Control, ESP32 on Wi-Fi | Turn on in Hardware controls. This PC only unless you allow your home network. |
| Serial | Arduino Uno or Nano, anything with a COM port | Tick the board's COM port in Hardware controls. Only ticked ports are opened. |
| Stream Deck | Keys and Stream Deck + dials | Settings > Stream Deck > Add to Stream Deck |

## Serial: what the board sends

One control per line, at the speed picked in Hardware controls (115200 by default):

```
knob1 512        a knob or fader, 0 to 1023 (what analogRead gives)
fader 0.5        or 0.0 to 1.0
slider 64 127    or any range: value, then the top of the range
btn1 1           a button: 1 when pressed, 0 when let go
```

A minimal Arduino sketch with one knob on A0 and one button on pin 2:

```cpp
int lastKnob = -1, lastBtn = -1;
void setup() { Serial.begin(115200); pinMode(2, INPUT_PULLUP); }
void loop() {
  int knob = analogRead(A0);
  if (abs(knob - lastKnob) > 3) { Serial.print("knob1 "); Serial.println(knob); lastKnob = knob; }
  int btn = digitalRead(2) == LOW ? 1 : 0;
  if (btn != lastBtn) { Serial.print("btn1 "); Serial.println(btn); lastBtn = btn; }
  delay(5);
}
```

## OSC: what the app sends

Any address with a number: faders 0 to 1, buttons 0 or 1 (or true and false). Send it to the address and port shown
in Hardware controls. Only senders on this PC, or on your home network if you allowed it, are accepted.

## Safety

- Nothing on the network can do more than the Stream Deck can: levels, mutes, presets, effects on or off, the output switch, and Voice FX voices (it can switch a voice on the voice changer, nothing else about effects).
- OSC never accepts senders from outside your home network, even if a router forwards the port.
- Serial ports are only opened when you tick them, so printers and other serial devices are left alone.

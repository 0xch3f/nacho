# Nacho

A desk (or fridge) buddy for the M5Stack Cardputer ADV that shows your coding agents and lets you answer them.
Every running agent is a terminal cursor with eyes. Works with Claude Code; Codex and Gemini adapters are included.

<img src="docs/nacho.jpg" width="640" alt="Nacho on a Cardputer ADV: one buddy working, one with a tick, ready to read">

[![Nacho in action](docs/demo.gif)](docs/demo.mp4)

**[Watch the demo with sound](docs/demo.mp4)** (40 seconds)

| | |
|---|---|
| ![Three buddies on a line, one with a tick above it](docs/screens/crew.png)<br>Every agent is a buddy. This one just finished | ![A command with Allow and Deny](docs/screens/approve.png)<br>Approve or deny from across the room |
| ![A question with three answers](docs/screens/question.png)<br>Answer its questions | ![Sound waves around a buddy](docs/screens/talk.png)<br>Hold a key and talk. Speech stays on your Mac |
| ![A reply in plain text](docs/screens/read.png)<br>Read the whole reply | ![A list of projects](docs/screens/start.png)<br>Start a new agent in any project |

## You need

- An [M5Stack Cardputer ADV](https://docs.m5stack.com/en/core/Cardputer-Adv) and a USB-C cable
- A Mac with Python 3.9 or newer, and the Xcode command line tools
- [Claude Code](https://code.claude.com). Codex and Gemini CLI adapters are written but untested

## Set up

```sh
git clone https://github.com/0xch3f/nacho.git && cd nacho
python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
bin/nacho flash            # plug the Cardputer in first. If it isn't found: switch it off, hold G0 while plugging in
bin/nacho run              # leave this running, or use: bin/nacho autostart on
bin/nacho connect claude   # adds hooks to ~/.claude/settings.json and keeps a backup
```

Flashing replaces whatever firmware is on the Cardputer. The first run downloads the build tools, and later a speech model.
To type just `nacho` from anywhere: `ln -s "$PWD/bin/nacho" /opt/homebrew/bin/nacho`.

Start a new Claude Code session and it appears.

## Without the cable

```sh
bin/nacho wifi             # with the cable in. Run it once per network: it remembers five and picks whichever is in range
bin/nacho wifi --later     # save a network that isn't in range right now
bin/nacho wifi --list      # or --forget NAME
bin/nacho flash            # updates it over Wi-Fi when the cable isn't in
```

Nacho and the Mac have to be on the same network. It takes about half a minute to change over when you arrive somewhere else.
An update goes into a spare slot and is checked before it's used. If the new version can't reach your Mac within three minutes,
Nacho goes back to the old one by itself.

## What you see

| Buddy | Meaning |
|---|---|
| Typing its way along the line | Working. The little ones behind it are subagents |
| Hopping under a `!` or `?` | Wants approval, or has a question |
| Does a flip and smiles | Finished. The tick goes once you've seen it |
| Keeled over | Hit an error |
| Flattened to a blinking `_` | Asleep: nothing for a while |

A solid block is Claude, an outline is Codex, a double bar is Gemini. Two agents of the same kind differ in build.
Each is labelled with the folder its agent works in.
Pick the device up after two minutes away and it tells you what you missed. Lay it face down and it naps, silently.

Nacho makes low, short animal noises rather than beeping. They're made in `tools/make_sounds.py`, where `STYLE` picks the voice; [demo.mp4](docs/demo.mp4) has them with sound.

## Keys

| Key | Does |
|---|---|
| Hold `Space` or `G0` | Talk to the selected agent. You see the text before it's sent |
| `Enter` | Type a message, or send it |
| `Y` / `N` | Allow / deny. Long commands make you page to the end first |
| `T`, or hold `Space` on a request | Deny it and say what you want instead |
| `1`-`9` | Answer a question |
| `A` | Start a new agent: pick a project, then say or type the task. `Enter` with nothing written opens a blank session |
| `R` | Read the selected agent's last reply in full. `Space` or `Enter` answers it from there |
| `,` `/` | Pick an agent, or turn the page |
| `;` `.` | Scroll. Hold to keep going |
| `Esc` (top left) | Back |
| `-` `=` | Volume |
| `Tab` | Help |

Replies are simplified to fit: tables become lists, long code is shortened, and anything past 8,000 characters is left on your Mac.
A request that arrives while you're reading makes its sound and waits for `Esc`.

You can always answer on the Mac instead. Whichever comes first wins.

## Starting an agent

`A` lists the projects you've already trusted in Claude Code, latest first. If one is missing, run `claude` in it once on the Mac.
The agent opens in a Terminal window on your Mac with your usual Claude settings, so in auto mode it only asks about riskier things.
The Mac has to be awake and logged in. Nacho can only pick from that list, so it can't open an agent anywhere else.

## Swapping agents

```sh
bin/nacho connect codex
bin/nacho disconnect claude
```

| | Claude Code | Codex | Gemini CLI |
|---|---|---|---|
| Live status | yes | yes | yes |
| Approve from the device | yes | yes, for 60 s, then Codex asks on the Mac | no, its hooks can't grant permission |
| Answer questions | yes | no | no |
| Message it while it works | yes | yes | yes |
| Message it while it's idle | yes | no | no |
| Tested against the real CLI | yes, 2.1.357 | **not yet** | **not yet** |

To add another one, write a file like `bridge/nacho/agents/codex.py` and list it in `agents/__init__.py`.
The hub and the firmware don't know which agent is which.

## Privacy and safety

- Speech is transcribed on the Mac with whisper.cpp. Audio is never saved or uploaded.
- Wi-Fi traffic is AES-256-GCM encrypted. The key and your Wi-Fi password travel over the USB cable only. They're stored unencrypted on the device, so change the passwords if you lose it.
- Updates over Wi-Fi are accepted only through that same encrypted link. Replies are kept in memory on the Mac, not on disk.
- Anyone holding the device can approve commands and start agents in your projects. Unplug it, or stop the bridge, if that matters where it lives.
- Commands too long to show in full can't be approved on the device, and hidden characters are spelled out.
- If the bridge isn't running, the hooks do nothing. `NACHO_OFF=1` skips them for one session.

## Layout

| Path | What |
|---|---|
| `firmware/lib/buddy` | Buddies, screens and input rules. No hardware code, so it also runs on the Mac |
| `firmware/src` | Cardputer glue: display, keys, sound, mic, motion, USB, Wi-Fi, updates |
| `bridge/nacho` | Mac side: `hub.py`, `links.py`, `start.py`, `voice.py`, `agents/` |
| `tools` | Makes the fonts, the pet noises, the demo videos and the screenshots |
| `sim` | Simulated device, UI tests, and the demo above |

```sh
.venv/bin/python -m unittest discover -s tests
sim/build.sh test_ui && build/test_ui
```

## License

MIT, see [LICENSE](LICENSE). The font is JetBrains Mono, under the SIL Open Font License (`art/fonts`).
An independent project, not affiliated with M5Stack, Anthropic, OpenAI or Google.

"""Runs the game with a virtual gamepad playing a timed button script (controller testing).

Usage:
  python tools/gamepad-run.py --pad x360|ds4 --drivers sdl3|xinput --script "12:A,16:A,..."
         [--seconds 60] [--name padrun] [--capture 14,22] [--seed N] [--no-fresh-save]

Needs the ViGEmBus driver (github.com/nefarius/ViGEmBus) and the vgamepad package
(pip install vgamepad). The pad is plugged in before the game starts and unplugged afterwards.

--pad x360  a virtual Xbox 360 pad, which Windows exposes through XInput.
--pad ds4   a virtual DualShock 4, a DirectInput/HID pad (SDL reads it; XInput doesn't see it).
--drivers   the runtime's input backends (hid.drivers): "sdl3" (the default build setting) or
            "xinput" (the native XInput backend). SDL runs also set hid.sdl.background_events, so the
            pad works while the game window isn't in front.

The script takes the same "seconds:BUTTON" entries as scripts\\run-game.ps1 -InputScript, timed
from the moment fablepub.exe starts: A B X Y LB RB LT RT UP DOWN LEFT RIGHT START BACK LS RS, and
LSUP LSDOWN LSLEFT LSRIGHT for the left stick. On a DualShock 4, A B X Y are Cross, Circle,
Square and Triangle, LB/RB are L1/R1, START is Options and BACK is Share. Each press is held for
120 ms. The game runs through scripts\\run-game.ps1 (Release, fresh saves unless --no-fresh-save),
so its logs and captures land where that script puts them.
"""
import argparse
import os
import subprocess
import sys
import time

import vgamepad as vg

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HOLD = 0.12

X360 = {
    'A': vg.XUSB_BUTTON.XUSB_GAMEPAD_A, 'B': vg.XUSB_BUTTON.XUSB_GAMEPAD_B,
    'X': vg.XUSB_BUTTON.XUSB_GAMEPAD_X, 'Y': vg.XUSB_BUTTON.XUSB_GAMEPAD_Y,
    'LB': vg.XUSB_BUTTON.XUSB_GAMEPAD_LEFT_SHOULDER, 'RB': vg.XUSB_BUTTON.XUSB_GAMEPAD_RIGHT_SHOULDER,
    'START': vg.XUSB_BUTTON.XUSB_GAMEPAD_START, 'BACK': vg.XUSB_BUTTON.XUSB_GAMEPAD_BACK,
    'LS': vg.XUSB_BUTTON.XUSB_GAMEPAD_LEFT_THUMB, 'RS': vg.XUSB_BUTTON.XUSB_GAMEPAD_RIGHT_THUMB,
    'UP': vg.XUSB_BUTTON.XUSB_GAMEPAD_DPAD_UP, 'DOWN': vg.XUSB_BUTTON.XUSB_GAMEPAD_DPAD_DOWN,
    'LEFT': vg.XUSB_BUTTON.XUSB_GAMEPAD_DPAD_LEFT, 'RIGHT': vg.XUSB_BUTTON.XUSB_GAMEPAD_DPAD_RIGHT,
}
DS4 = {
    'A': vg.DS4_BUTTONS.DS4_BUTTON_CROSS, 'B': vg.DS4_BUTTONS.DS4_BUTTON_CIRCLE,
    'X': vg.DS4_BUTTONS.DS4_BUTTON_SQUARE, 'Y': vg.DS4_BUTTONS.DS4_BUTTON_TRIANGLE,
    'LB': vg.DS4_BUTTONS.DS4_BUTTON_SHOULDER_LEFT, 'RB': vg.DS4_BUTTONS.DS4_BUTTON_SHOULDER_RIGHT,
    'START': vg.DS4_BUTTONS.DS4_BUTTON_OPTIONS, 'BACK': vg.DS4_BUTTONS.DS4_BUTTON_SHARE,
    'LS': vg.DS4_BUTTONS.DS4_BUTTON_THUMB_LEFT, 'RS': vg.DS4_BUTTONS.DS4_BUTTON_THUMB_RIGHT,
}
DS4_DPAD = {
    'UP': vg.DS4_DPAD_DIRECTIONS.DS4_BUTTON_DPAD_NORTH, 'DOWN': vg.DS4_DPAD_DIRECTIONS.DS4_BUTTON_DPAD_SOUTH,
    'LEFT': vg.DS4_DPAD_DIRECTIONS.DS4_BUTTON_DPAD_WEST, 'RIGHT': vg.DS4_DPAD_DIRECTIONS.DS4_BUTTON_DPAD_EAST,
}
STICK = {'LSUP': (0.0, 1.0), 'LSDOWN': (0.0, -1.0), 'LSLEFT': (-1.0, 0.0), 'LSRIGHT': (1.0, 0.0)}


class Pad:
    def __init__(self, kind):
        self.kind = kind
        self.pad = vg.VX360Gamepad() if kind == 'x360' else vg.VDS4Gamepad()
        self.pad.reset()
        self.pad.update()

    def press(self, name):
        p = self.pad
        if name in STICK:
            x, y = STICK[name]
            # vgamepad's DS4 stick y runs the other way from XInput's.
            p.left_joystick_float(x, y if self.kind == 'x360' else -y)
        elif name in ('LT', 'RT'):
            (p.left_trigger_float if name == 'LT' else p.right_trigger_float)(1.0)
        elif self.kind == 'ds4' and name in DS4_DPAD:
            p.directional_pad(DS4_DPAD[name])
        else:
            p.press_button((X360 if self.kind == 'x360' else DS4)[name])
        p.update()
        time.sleep(HOLD)
        p.reset()
        p.update()

    def close(self):
        self.pad.reset()
        self.pad.update()
        del self.pad


def parse_script(text):
    events = []
    for entry in filter(None, (e.strip() for e in text.replace(';', ',').split(','))):
        t, name = entry.split(':', 1)
        name = name.strip().upper()
        if name not in X360 and name not in STICK and name not in ('LT', 'RT'):
            raise SystemExit(f'unknown button {name!r} in {entry!r}')
        events.append((float(t), name))
    return sorted(events)


def game_running():
    out = subprocess.run(['tasklist', '/FI', 'IMAGENAME eq fablepub.exe', '/NH'],
                         capture_output=True, text=True).stdout
    return 'fablepub.exe' in out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--pad', choices=('x360', 'ds4'), required=True)
    ap.add_argument('--drivers', choices=('sdl3', 'xinput'), default='sdl3')
    ap.add_argument('--script', required=True)
    ap.add_argument('--seconds', type=int, default=60)
    ap.add_argument('--name', default='padrun')
    ap.add_argument('--capture', default='')
    ap.add_argument('--seed', type=int, default=-1)
    ap.add_argument('--no-fresh-save', action='store_true')
    a = ap.parse_args()
    events = parse_script(a.script)

    pad = Pad(a.pad)
    print(f'plugged in a virtual {a.pad} pad; hid.drivers={a.drivers}', flush=True)
    time.sleep(1.5)  # let Windows and SDL see the pad before the game starts

    extra = [f'--hid.drivers={a.drivers}']
    if a.drivers == 'sdl3':
        extra.append('--hid.sdl.background_events=true')
    ps = (f"& '{ROOT}\\scripts\\run-game.ps1' -Config Release -Seconds {a.seconds} -Name {a.name}"
          + ('' if a.no_fresh_save else ' -FreshSave')
          + (f' -Seed {a.seed}' if a.seed >= 0 else '')
          + (f' -Capture {a.capture}' if a.capture else '')
          + " -Extra @(" + ','.join(f"'{x}'" for x in extra) + ')')
    game = subprocess.Popen(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-Command', ps])

    deadline = time.time() + 60
    while not game_running():
        if time.time() > deadline or game.poll() is not None:
            pad.close()
            raise SystemExit('fablepub.exe did not start')
        time.sleep(0.1)
    start = time.time()
    print('game started; playing the script', flush=True)
    for t, name in events:
        wait = t - (time.time() - start)
        if wait > 0:
            time.sleep(wait)
        if not game_running():
            print(f'{t:.1f}s: game exited, stopping', flush=True)
            break
        pad.press(name)
    game.wait()
    pad.close()
    print('pad unplugged', flush=True)
    return game.returncode


if __name__ == '__main__':
    sys.exit(main())

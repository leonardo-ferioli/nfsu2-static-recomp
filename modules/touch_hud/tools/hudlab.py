#!/usr/bin/env python3
"""Sends commands to a running `nfsu2_launcher64 --hud-lab` and prints the answers (see hud_lab_glue.hpp for the protocol).

    python modules/touch_hud/tools/hudlab.py list
    python modules/touch_hud/tools/hudlab.py "set 3fa2 dx=-40 scale=0.8" "snap"
    python modules/touch_hud/tools/hudlab.py --dir hud_lab save touch_v1

Every argument is one command. The game polls the folder a few times a second; the answer is printed when it arrives.

The touch controls (touch_layout.ini in the touch assets folder; the running game shows each change at once):

    python modules/touch_hud/tools/hudlab.py --assets "<touch assets folder>" touch list
    python modules/touch_hud/tools/hudlab.py --assets ... touch gas scale=1.2
    python modules/touch_hud/tools/hudlab.py --assets ... touch gas,brake,nitro,handbrake around=gas scale=1.1
(see modules/touch_hud/tools/touch_layout_edit.py for every setting)
"""
import argparse
import os
import sys
import time
import uuid


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--dir", default="hud_lab", help="the lab folder the game was started with (--hud-lab-dir)")
    parser.add_argument("--timeout", type=float, default=15.0, help="seconds to wait for the answer")
    parser.add_argument("--assets", default=os.environ.get("NFSU2_TOUCH_ASSETS", ""),
                        help="the touch assets folder (--touch-assets), for the `touch` commands; or the NFSU2_TOUCH_ASSETS variable")
    parser.add_argument("commands", nargs="+", help="one command per argument; a single argument without quotes is joined: `hudlab.py save touch_v1`")
    args = parser.parse_args()

    commands = args.commands
    if commands[0].split()[:1] == ["touch"]:
        # The touch controls: edited here in touch_layout.ini, no round trip through the game (it watches the file).
        if not args.assets:
            print("error: touch commands need --assets (the folder with touch_layout.ini)", file=sys.stderr)
            return 2
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import touch_layout_edit
        words = commands[0].split()[1:] + commands[1:] if len(commands) > 1 and " " not in commands[0] else None
        groups = [words] if words is not None else [c.split()[1:] for c in commands]
        code = 0
        for group in groups:
            result, lines = touch_layout_edit.run(args.assets, group)
            print("\n".join(lines))
            code = max(code, result)
        return code
    first_word = commands[0].split()[0].lower() if commands[0].split() else ""
    # `hudlab.py save touch_v1` (no quotes) is one command, `hudlab.py list status` (known one-word commands) are two.
    one_word = {"list", "layouts", "status", "help"}
    if len(commands) > 1 and first_word not in one_word and not any(" " in c for c in commands):
        commands = [" ".join(commands)]

    if not os.path.isdir(args.dir):
        print(f"error: {args.dir} does not exist: start the game with --hud-lab (and --hud-lab-dir)", file=sys.stderr)
        return 2
    command_file = os.path.join(args.dir, "cmd.txt")
    reply_file = os.path.join(args.dir, "reply.txt")
    if os.path.exists(command_file):
        print("error: the previous command was not picked up yet (is the game running with --hud-lab?)", file=sys.stderr)
        return 2
    request_id = uuid.uuid4().hex[:8]
    try:
        os.remove(reply_file)
    except FileNotFoundError:
        pass
    temporary = command_file + ".tmp"
    with open(temporary, "w", encoding="utf-8", newline="\n") as handle:
        handle.write(f"#id {request_id}\n")
        for command in commands:
            handle.write(command.strip() + "\n")
    os.replace(temporary, command_file)

    deadline = time.time() + args.timeout
    while time.time() < deadline:
        try:
            with open(reply_file, "r", encoding="utf-8") as handle:
                lines = handle.read().splitlines()
        except FileNotFoundError:
            lines = []
        if lines and lines[0] == f"#id {request_id}":
            print("\n".join(lines[1:]))
            return 1 if any(line.startswith("error:") for line in lines[1:]) else 0
        time.sleep(0.1)
    print("error: no answer: is the game running with --hud-lab, and is it past the loading screens?", file=sys.stderr)
    return 3


if __name__ == "__main__":
    sys.exit(main())

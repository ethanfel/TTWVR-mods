"""Short, explicit forward-axis test on the same host as the game."""
import argparse
import time
import socket
from .output import PORT, Sender


def hold(sender, axis, seconds):
    end = time.perf_counter() + seconds
    while time.perf_counter() < end:
        sender.send(axis, time.perf_counter())
        time.sleep(1 / 60)


def main():
    parser = argparse.ArgumentParser()
    modes=parser.add_mutually_exclusive_group(required=True)
    modes.add_argument("--axis", type=float, choices=(0.35, 0.75, 0.85, 1.0))
    modes.add_argument("--both", action="store_true", help="slow pulse, pause, faster pulse, stop")
    modes.add_argument("--probe", action="store_true", help="record eligibility while sending only zero")
    parser.add_argument("--seconds", type=float, default=1.5)
    args = parser.parse_args()
    if not 0.1 <= args.seconds <= 4:
        parser.error("Choose a pulse of 0.1 to 4 seconds")
    sender = Sender(PORT)
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as diag:
            diag.sendto(b"WCD1", ("127.0.0.1",PORT))
        hold(sender, 0, 1.)
        if args.both:
            hold(sender, .35, args.seconds)
            hold(sender, 0., 1.5)
            hold(sender, .75, args.seconds)
        elif args.probe:
            hold(sender, 0., 1.)
        else:
            hold(sender, args.axis, args.seconds)
        hold(sender, 0, 0.4)
    finally:
        sender.close()


if __name__ == "__main__":
    main()

import argparse
import codecs
from collections import deque
from queue import Empty, SimpleQueue
import sys
from threading import Thread

import serial
from serial.tools.miniterm import Console, NoTerminal


UP = "\x1b[A"
DOWN = "\x1b[B"
QUIT = "\x1d"
CLEAR_LINE = "\r\x1b[2K"


def read_keys(terminal, keys):
    sequence = ""
    while True:
        key = terminal.getkey()
        if not key:
            keys.put(QUIT)
            return
        for character in key:
            if character == QUIT:
                keys.put(QUIT)
                return
            if not sequence and character != "\x1b":
                keys.put(character)
            else:
                sequence += character
                if len(sequence) == 2 and character not in "[O":
                    sequence = ""
                elif len(sequence) > 2 and ("@" <= character <= "~" or len(sequence) >= 16):
                    if sequence in (UP, "\x1bOA"):
                        keys.put(UP)
                    elif sequence in (DOWN, "\x1bOB"):
                        keys.put(DOWN)
                    sequence = ""


class Monitor:
    def __init__(self, terminal, port):
        self.terminal = terminal
        self.port = port
        self.history = deque(maxlen=64)
        self.position = 0
        self.line = ""
        self.draft = ""
        self.output_tail = ""

    def receive(self, text):
        if not text:
            return
        if self.line:
            self.terminal.write(CLEAR_LINE + self.output_tail)
        self.output_tail = (self.output_tail + text).rsplit("\n", 1)[-1].rstrip("\r")
        self.terminal.write(text + self.line)

    def edit(self, text):
        self.line = text
        self.terminal.write(CLEAR_LINE + self.output_tail + self.line)

    def handle_key(self, key):
        if key == QUIT:
            return False
        if key in ("\r", "\n"):
            if self.line.strip() and (not self.history or self.history[-1] != self.line):
                self.history.append(self.line)
            self.terminal.write("\r\n")
            self.port.write((self.line + "\r\n").encode("utf-8"))
            self.line = self.draft = self.output_tail = ""
            self.position = len(self.history)
        elif key == UP and self.position > 0:
            if self.position == len(self.history):
                self.draft = self.line
            self.position -= 1
            self.edit(self.history[self.position])
        elif key == DOWN and self.position < len(self.history):
            self.position += 1
            self.edit(self.draft if self.position == len(self.history) else self.history[self.position])
        elif key in ("\b", "\x7f"):
            if self.line:
                self.edit(self.line[:-1])
        elif key == "\x03":
            self.position = len(self.history)
            self.draft = ""
            self.edit("")
        elif key.isprintable():
            self.line += key
            self.terminal.write(key)
        return True


def run(port):
    terminal = Console()
    keys = SimpleQueue()
    monitor = Monitor(terminal, port)
    decoder = codecs.getincrementaldecoder("utf-8")(errors="replace")
    filter_output = NoTerminal()
    print(f"--- VerifEye | {port.name} {port.baudrate} 8N1 | Up/Down: history | Ctrl+]: exit ---",
          file=sys.stderr)
    terminal.setup()
    try:
        Thread(target=read_keys, args=(terminal, keys), daemon=True).start()
        while True:
            try:
                while True:
                    if not monitor.handle_key(keys.get_nowait()):
                        return
            except Empty:
                pass
            received = port.read(port.in_waiting or 1)
            monitor.receive(filter_output.rx(decoder.decode(received)))
    finally:
        terminal.cleanup()
        terminal.write("\r\n")


def main():
    parser = argparse.ArgumentParser(description="VerifEye serial monitor with session history")
    parser.add_argument("port")
    parser.add_argument("baud", type=int)
    args = parser.parse_args()
    try:
        with serial.Serial(args.port, args.baud, timeout=0.02, write_timeout=1.0, exclusive=True) as port:
            run(port)
    except KeyboardInterrupt:
        pass
    except OSError as error:
        parser.exit(1, f"Monitor: {error}\n")


if __name__ == "__main__":
    main()

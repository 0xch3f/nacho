"""Stands in for Terminal in the `start` live test: runs a script in a terminal nobody sees."""
import fcntl
import os
import pty
import struct
import sys
import termios

if os.fork():
    os._exit(0)
os.setsid()
pid, fd = pty.fork()
if pid == 0:
    env = {k: v for k, v in os.environ.items() if not k.startswith("CLAUDE")}
    os.execve("/bin/zsh", ["/bin/zsh", sys.argv[1]], dict(env, TERM="xterm-256color"))
fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", 40, 110, 0, 0))
while True:
    try:
        if not os.read(fd, 65536):
            break
    except OSError:
        break

"""End to end with a real Claude Code session and the simulated device. Uses a little of your Claude usage.

    tests/live.py <scenario> <trusted project folder> <output folder>      scenarios: device, mac, start, blank

In the last two the simulated device opens the agent itself. NACHO_OPEN=/usr/bin/open puts it in a real Terminal window.
"""
import fcntl
import json
import os
import pty
import re
import shutil
import struct
import subprocess
import sys
import termios
import threading
import time

ROOT = os.path.realpath(os.path.join(os.path.dirname(__file__), ".."))
SCN, PROJ, OUT = sys.argv[1:4]
HOME = "/tmp/db-%s-%d" % (SCN, os.getpid())     # unix socket paths must stay short
os.makedirs(HOME, exist_ok=True)
os.makedirs(OUT, exist_ok=True)
models = os.path.expanduser("~/.nacho/models")
if os.path.isdir(models):
    os.symlink(models, HOME + "/models")
CTL, SETTINGS = HOME + "/ctl", HOME + "/settings.json"
open(CTL, "w").close()
env = {k: v for k, v in os.environ.items() if not k.startswith("CLAUDE")}
if SCN in ("start", "blank"):
    env["NACHO_OPEN"] = os.environ.get("NACHO_OPEN") or sys.executable + " " + os.path.join(ROOT, "tests", "window.py")
    with open(HOME + "/config.json", "w") as f:
        json.dump({"folders": [os.path.realpath(PROJ)]}, f)
env.update(NACHO_HOME=HOME, SIM_CTL=CTL, TERM="xterm-256color")
T0 = time.time()
TAG = str(os.getpid())                         # fresh file names, so runs never collide
log, screen, ok = [], [""], True


def stamp(s):
    print("%5.1f  %s" % (time.time() - T0, s), flush=True)


def cli(*a):
    return subprocess.run([ROOT + "/bin/nacho", *a], env=env, capture_output=True, text=True).stdout


cli("connect", "claude", "--config", SETTINGS)
bridge = subprocess.Popen([ROOT + "/bin/nacho", "run", "--sim", ROOT + "/build/device"], env=env, stderr=subprocess.PIPE, text=True)


def pump_log():
    for line in bridge.stderr:
        log.append(line.rstrip())
        if line.strip() and "ggml" not in line and "whisper" not in line:
            stamp("  | " + line.rstrip()[:190])


threading.Thread(target=pump_log, daemon=True).start()
pid, fd = pty.fork()
if pid == 0:
    if SCN in ("start", "blank"):
        os.execvp("cat", ["cat"])
    os.chdir(PROJ)
    os.execvpe("claude", ["claude", "--model", "haiku", "--permission-mode", "default", "--settings", SETTINGS], env)
fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", 40, 110, 0, 0))


def pump_screen():
    while True:
        try:
            d = os.read(fd, 65536).decode("utf8", "ignore")
        except OSError:
            return
        d = re.sub(r"\x1b\[[0-9;?<>=]*[A-Za-z~]|\x1b\][^\x07]*\x07|\x1b[()][A-B0-2]|\x1b[=>78]", " ", d)
        screen[0] += re.sub(r"\s+", " ", d)


threading.Thread(target=pump_screen, daemon=True).start()


def wait(what, test, secs=30):
    global ok
    end = time.time() + secs
    while time.time() < end:
        if test():
            stamp("PASS " + what)
            return True
        time.sleep(.05)
    ok = False
    stamp("FAIL " + what)
    return False


def logged(rx, since=0):
    return any(re.search(rx, x) for x in log[since:])


def dev(*cmds):
    with open(CTL, "a") as f:
        f.write("".join(c + "\n" for c in cmds))


def shot(n):
    dev("shot %s/%s.ppm" % (OUT, n))
    time.sleep(.25)


def prompt(s):
    os.write(fd, s.encode())
    time.sleep(.5)
    os.write(fd, b"\r")


def close_ours():
    """The agent this test opened: the only one told about our private home folder."""
    for p in subprocess.run(["pgrep", "-x", "claude"], capture_output=True, text=True).stdout.split():
        if "NACHO_START=" in (e := subprocess.run(["ps", "-Eww", "-o", "command=", "-p", p], capture_output=True, text=True).stdout) and "NACHO_HOME=" + HOME in e:
            os.kill(int(p), 15)


def exists(n):
    return os.path.exists(os.path.join(PROJ, n))


wait("bridge attached the device", lambda: logged("connected over sim"), 10)
if SCN not in ("start", "blank"):
    wait("session appears on the device", lambda: "proj" in cli("status"), 20)
time.sleep(1.5)
if SCN == "device":
    prompt("Run the bash command `touch alder" + TAG + ".txt`. Then use AskUserQuestion to ask me one question: red or blue? Then tell me what I picked.")
    wait("approval reaches the device", lambda: logged("sound: ask"))
    time.sleep(.9)
    shot("1-approve")
    m = len(log)
    dev("key y")
    wait("question reaches the device", lambda: logged("sound: ask", m))
    time.sleep(.9)
    shot("2-question")
    wait("the approved command ran", lambda: exists("alder" + TAG + ".txt"), 5)
    m = len(log)
    dev("key 2")
    wait("turn finishes", lambda: logged("sound: done", m))
    wait("Claude saw the pick", lambda: re.search(r"[Bb]lue", screen[0][-1500:]), 5)
    time.sleep(1)
    shot("3-done")
    m = len(log)
    dev("key r")
    wait("asks for the whole reply", lambda: logged('"t":"read"', m), 5)
    time.sleep(1)
    shot("3-reading")                            # and the spoken message below is sent from this page
    m, n = len(log), len(screen[0])
    dev("talk " + OUT + "/clip.raw")
    time.sleep(1)
    shot("4-listening")
    wait("recording ends", lambda: logged('rec.*stop', m), 10)
    time.sleep(1.5)
    for _ in range(12):                          # Enter does nothing until the words are on screen
        shot("5-transcript")
        dev("enter")
        time.sleep(1)
        if logged('"t":"say"', m):
            break
    wait("voice message woke the idle session", lambda: "PINEAPPLE" in screen[0][n:], 25)
    wait("and it shows as finished", lambda: re.search(r"proj +done", cli("status")), 10)
    shot("6-after")
elif SCN == "blank":
    dev("key a")
    wait("asks for the projects", lambda: logged('"t":"dirs"'), 5)
    time.sleep(1)
    dev("enter")
    time.sleep(.7)
    shot("13-blank")
    dev("enter")
    wait("a blank agent shows up, with nothing to do", lambda: re.search("proj +idle", cli("status")), 25)
    time.sleep(3)
    wait("and stays that way", lambda: re.search("proj +idle", cli("status")), 1)
    shot("14-idle")
    dev("enter", "type say only the word MANGO")
    time.sleep(.5)
    dev("enter")
    wait("it takes its first message from the device", lambda: re.search("proj +done +MANGO", cli("status")), 30)
    close_ours()
elif SCN == "start":
    dev("key a")
    wait("asks for the projects", lambda: logged('"t":"dirs"'), 5)
    time.sleep(1)
    shot("10-projects")
    dev("enter")
    time.sleep(.6)
    dev("type use AskUserQuestion to ask me: red or blue? then run the bash command: touch start" + TAG + ".txt and say done")
    time.sleep(.5)
    shot("11-task")
    dev("enter")
    wait("the new agent shows up", lambda: "proj" in cli("status"), 25)
    wait("its question reaches the device", lambda: logged("sound: ask"), 30)
    time.sleep(.9)
    shot("12-asks")
    m = len(log)
    dev("key 1")
    for _ in range(300):                         # whether it asks before the command depends on your Claude settings
        if logged("sound: ask", m):
            time.sleep(.9)
            m = len(log)
            dev("key y")
        if logged("sound: done", m):
            break
        time.sleep(.1)
    wait("it finishes", lambda: logged("sound: done", m), 1)
    wait("the work was done", lambda: exists("start" + TAG + ".txt"), 3)
    dev("enter", "type say the word MANGO")
    time.sleep(.5)
    dev("enter")
    wait("it takes another message and finishes", lambda: re.search("proj +done +MANGO", cli("status")), 30)
    close_ours()
else:
    prompt("Run the bash command `touch teak" + TAG + ".txt`, and after that finishes run `sleep 4 && touch elm" + TAG + ".txt` as a second separate command. Finish by saying done.")
    wait("approval reaches the device", lambda: logged("sound: ask"))
    wait("and the Mac at the same time", lambda: "Do you want to proceed" in screen[0], 5)
    time.sleep(.6)
    m = len(log)
    os.write(fd, b"\r")
    wait("answering on the Mac ran it", lambda: exists("teak" + TAG + ".txt"), 10)
    wait("second approval replaces the first", lambda: logged("sound: ask", m))
    time.sleep(.9)
    shot("7-second")
    m, n = len(log), len(screen[0])
    dev("key t", "type use the name olive" + TAG + ".txt instead of elm" + TAG + ".txt")
    time.sleep(.5)
    shot("8-deny-reason")
    dev("enter")
    wait("Claude tries again with the correction", lambda: logged("sound: ask", m))
    time.sleep(.9)
    shot("9-corrected")
    dev("key y")
    time.sleep(1.2)
    dev("enter", "type when you finish, say the word COCONUT")
    time.sleep(.4)
    dev("enter")
    wait("message goes out mid-turn", lambda: logged(r'"say"', m), 5)
    wait("turn finishes", lambda: logged("sound: done", m))
    wait("Claude got the mid-turn message", lambda: "COCONUT" in screen[0][n:], 15)
    wait("the corrected file exists", lambda: exists("olive" + TAG + ".txt") and not exists("elm" + TAG + ".txt"), 3)
print(cli("status"))
os.write(fd, b"\x03")
time.sleep(.4)
os.write(fd, b"\x03")
wait("closing Claude clears it off the device", lambda: "no agents" in cli("status"), 15)
bridge.terminate()
bridge.wait(10)
shutil.rmtree(HOME, ignore_errors=True)       # the models link is removed, not followed
with open(OUT + "/%s-screen.txt" % SCN, "w") as f:
    f.write(screen[0])
print("ALL PASS" if ok else "SOME FAILED", flush=True)
os._exit(0 if ok else 1)

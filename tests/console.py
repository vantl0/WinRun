"""Runs console.exe in a pseudo-terminal, types answers when asked, and checks the screen. usage: console.py engine console.exe"""
import fcntl, os, pty, select, struct, sys, termios, time

pid, fd = pty.fork()
if pid == 0:
    time.sleep(0.1)
    os.execv(sys.argv[1], sys.argv[1:])
fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", 25, 80, 0, 0))
screen, end = b"", time.time() + 15

def until(text):
    global screen
    while text not in screen:
        if time.time() > end or not select.select([fd], [], [], 5)[0]:
            sys.exit(f"FAILED: waited for {text!r}, screen so far: {screen!r}")
        try:
            screen += os.read(fd, 4096)
        except OSError:
            sys.exit(f"FAILED: ended before {text!r}: {screen!r}")

for prompt, answer in [("Name: ", "Bob\n"), ("Age: ", "42\n"), ("Key? ", "x"), ("Secret: ", "éab\n"), ("continue . . . ", " "), ("Keys: ", "a\x1b[A\r"), ("More: ", "é"), ("Long: ", "a" * 31 + "é\x1b[15~"), ("Line: ", "hi\n"), ("waiting", "\x03"), ("console ok", "")]:
    until(prompt.encode())
    if answer:
        time.sleep(0.05)
        os.write(fd, answer.encode())
text = screen.decode()
for want in ["Bob is 42", "\x1b[", "red", "é€", "[x]", "stop 1"]:
    if want not in text:
        sys.exit(f"FAILED: {want!r} not in {text!r}")
if "éab" in text:
    sys.exit("FAILED: the hidden text was shown")
sys.exit(os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1]))

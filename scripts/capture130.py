import serial, sys, time
p = serial.Serial('/dev/ttyUSB0', 115200, timeout=1)
p.dtr = False; p.rts = False
end = time.time() + 130
while time.time() < end:
    d = p.read(4096)
    if d:
        sys.stdout.write(d.decode(errors='replace')); sys.stdout.flush()
p.close()

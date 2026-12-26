import subprocess, time, os, sys

game_dir = os.path.abspath("data game (pc)")
exe_path = os.path.join(game_dir, "speed.exe")

print(f"Launching {exe_path} in {game_dir}...")
proc = subprocess.Popen([exe_path], cwd=game_dir)
print(f"Process PID: {proc.pid}")

try:
    for i in range(10):
        time.sleep(1)
        ret = proc.poll()
        if ret is not None:
            print(f"Process exited early after {i+1}s with code {ret}")
            break
        print(f"Running... {i+1}s")
finally:
    if proc.poll() is None:
        print("Stopping process...")
        proc.terminate()
        proc.wait(timeout=3)

print("Finished run test.")

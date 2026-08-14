#!/usr/bin/env python3
"""
Name: Ashish
Enrollment No: 2025EET2800

tts_bridge.py
This script connects our simulated microcontroller to the computer's speakers.
It reads whatever QEMU prints out, and if it spots a line starting with [TTS], 
it tosses that text into a background thread to be spoken out loud. 
Using a background thread stops the audio command from freezing the emulator.
"""

import sys
import subprocess
import platform
import threading

def speak(text: str) -> None:
    """Runs the system's text-to-speech engine in the background so it doesn't block QEMU."""
    
    def _run_tts():
        os_name = platform.system()
        try:
            if os_name == "Darwin":
                # DEVNULL stops the Mac 'say' command from accidentally stealing keystrokes from QEMU
                subprocess.run(["say", text], check=True, stdin=subprocess.DEVNULL)
            elif os_name == "Linux":
                # Try espeak or espeak-ng for Linux machines
                for cmd in [["espeak", text], ["espeak-ng", text]]:
                    try:
                        subprocess.run(cmd, check=True, stdin=subprocess.DEVNULL)
                        return
                    except FileNotFoundError:
                        continue
                print(f"[BRIDGE] No TTS engine found – install espeak: {text}")
            elif os_name == "Windows":
                # Powershell speech synthesis for Windows
                ps_cmd = (
                    f"Add-Type -AssemblyName System.Speech; "
                    f"$s = New-Object System.Speech.Synthesis.SpeechSynthesizer; "
                    f"$s.Speak('{text}')"
                )
                subprocess.run(["powershell", "-Command", ps_cmd], check=True, stdin=subprocess.DEVNULL)
            else:
                print(f"[BRIDGE] Unsupported OS – would say: {text}")
        except subprocess.CalledProcessError as e:
            print(f"[BRIDGE] TTS error: {e}")

    # Fire off the audio in a separate thread and forget about it
    threading.Thread(target=_run_tts, daemon=True).start()

def main() -> None:
    print("[TTS Bridge] Running – watching for [TTS] lines from QEMU...", flush=True)
    print("[TTS Bridge] Press Ctrl+C to stop.", flush=True)

    try:
        # We use a while loop with readline() because it handles data pipes better
        while True:
            raw_line = sys.stdin.readline()
            if not raw_line:
                break # The emulator got closed, so we stop listening
                
            line = raw_line.strip()
            if not line:
                continue

            # Print out exactly what the emulator is saying so we can still read logs
            print(line, flush=True)

            # If the line is a speech command from our C code, send it to the speaker!
            if line.startswith("[TTS]"):
                text = line[5:].strip()
                if text:
                    print(f"[BRIDGE] Speaking: {text}", flush=True)
                    speak(text)

    except KeyboardInterrupt:
        pass
    finally:
        print("\n[TTS Bridge] Stopped.")

if __name__ == "__main__":
    main()
# Install Rain Tree 1.3.13 on an FM-1

This installs Rain Tree in place of the instrument currently running on your M-VAVE FM-1. If you are upgrading from Cherry Rain 1.3.12, the installer will show its current USB identity as `FM-1_8810312` before the update.

## Get the release

Download and extract the **v1.3.13 source archive**, or check out that tag. It includes the installer and the ready-to-install firmware. Open a terminal in the extracted folder, where you can see `requirements-install.txt`. [Firmware file](releases/v1.3.13/rain-tree-1.3.13.fwsc?raw=true) · [Release checksum](releases/v1.3.13/SHA256SUMS)

| Release detail | Expected value |
| --- | --- |
| Package | `rain-tree-1.3.13.fwsc` |
| SHA-256 | `5298620b5f3ca2ee2d828218efeaf7f22efc16de779f3e08e9d0e8754bd7300d` |
| USB identity after the update | `FM-1_8810313` |

## Install over USB

1. Connect the FM-1 with a USB **data** cable and close any software using its MIDI ports. If you have several FM-1s, leave just the one you want to update connected through the restart.

2. Set up Python 3.9 or newer. On macOS or Linux, run these commands from the project folder.

   ```sh
   python3 -m venv .venv
   . .venv/bin/activate
   python -m pip install -r requirements-install.txt
   ```

   On Windows, open **Command Prompt** and run the following instead.

   ```bat
   py -3 -m venv .venv
   .venv\Scripts\activate.bat
   python -m pip install -r requirements-install.txt
   ```

3. Check the download and read the identity of the connected instrument. The first command prints the SHA-256 for comparison with the table above. The second displays the current firmware identity and MIDI port.

   ```sh
   python -c "import hashlib, pathlib; print(hashlib.sha256(pathlib.Path('releases/v1.3.13/rain-tree-1.3.13.fwsc').read_bytes()).hexdigest())"
   python tools/fm1_install.py --info
   ```

4. If the checksum matches and the port belongs to your FM-1, start the update. The installer displays the package and device and asks for confirmation. Enter `y` to proceed.

   ```sh
   python tools/fm1_install.py releases/v1.3.13/rain-tree-1.3.13.fwsc
   ```

   Keep USB connected while the instrument checks the package, enters update mode, writes the firmware, and restarts. Wait for **`done: the FM-1 runs FM-1_8810313`**. Once the flowering tree appears, press a key to pluck a branch. [Quick-start guide](QUICKSTART.md)

## If the update stops

| What you see | What to do |
| --- | --- |
| `FM-1 not found` | Check the data cable and close MIDI applications. Run `--info` again. If the listed input has an unexpected name, add `--port "part of the name"` to both the info and install commands. |
| The loader did not appear, or the write was interrupted | Once the installer has stopped, reconnect USB and run the same install command again. If the device reports an `ota-` identity, the installer recognizes the waiting loader and writes the package. |
| The write finished but the FM-1 did not return | After the installer times out, power-cycle the FM-1 and run `--info`. The expected running identity is `FM-1_8810313`. |
| The screen says **RAIN TREE SAFE MODE** | Two failed starts can open this screen. USB-MIDI stays available for reinstalling with the same command. Press **PLAY** if you want to retry the installed instrument first. |

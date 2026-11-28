# Setup (everyone)

Linux/macOS. Windows: follow the upstream ESP-IDF guide for the same commit.

## 1. Clone

```sh
git clone https://github.com/hanzong111/ParcESP.git
cd ParcESP
git submodule update --init submodule/esp-mosaico-utils submodule/esp-mosaico-bsp
```

## 2. ESP-IDF at the pinned commit (everyone)

```sh
# Ubuntu packages
sudo apt-get install git wget flex bison gperf python3 python3-pip python3-venv \
    cmake ninja-build ccache libffi-dev libssl-dev dfu-util libusb-1.0-0

mkdir -p ~/esp && cd ~/esp
git clone https://github.com/espressif/esp-idf.git
cd esp-idf
git checkout 7b9cc1ac79f865983f59bb8ff3ff43eb74ff1dbe
git submodule update --init --recursive
./install.sh esp32s31
```

In every new terminal:

```sh
. ~/esp/esp-idf/export.sh
git -C "$IDF_PATH" rev-parse HEAD   # must print 7b9cc1ac79f8...
```

## 3. First build and preview

```sh
idf.py -C projects/parc -D IDF_TARGET=esp32s31 reconfigure   # downloads components
idf.py -C projects/parc app                                  # firmware app builds
python mosaico.py project sim --project projects/parc --interactive
```

Known issue: `idf.py build` (full build) currently fails the bootloader size check
(0x6120 > 0x6000) inherited from the template; `app` builds fine. Device installs go
through `python mosaico.py iris system-update`, which keeps the device's retained
bootloader. Tracked by backend.

## 4. Backend (backend part, and anyone running the full loop)

```sh
cd backend
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt
cp .env.example .env                  # PARC_MODE=mock works with no Agora account
.venv/bin/uvicorn app.main:app --host 0.0.0.0 --port 8000
```

If a ROS install puts `/opt/ros/...` on `PYTHONPATH`, run tests with
`env -u PYTHONPATH .venv/bin/python -m pytest -q`.

## 5. Device (when you have a board)

Read [docs/device-modes.md](../device-modes.md) and [docs/mosaico-cli.md](../mosaico-cli.md).

```sh
python mosaico.py recover                                   # blank/unverified board only
python mosaico.py iris system-update --project projects/parc
```

Never use `idf.py flash` or `esptool` directly (workspace rule).

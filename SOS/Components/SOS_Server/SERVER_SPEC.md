# SOS2 Server Specification

## Identity
| Item | Value |
|---|---|
| Hostname | SOS2 |
| Role | NOAA Science on a Sphere server; also hosts MPV for ambient audio |
| Hardware | Dell Precision T5810 |
| OS | Ubuntu 22.04 (per SOS installation manual) |
| SSH user | `sosdemo` (key authentication) |
| Display setup | TBD (SOS projectors + Display 2; see Troubleshooting/Monitor + Display) |

## Access
- SSH only works from an external computer
- Network share: `\\sos2\AuxShare`
- Copy commands: see `Documentation/SSH and SCP commands.md`

## Key Paths
| Path | Purpose |
|---|---|
| `/shared/sos/media/site-custom/Movies/` | Custom movies and their `playlist.sos` files |
| TBD | Active playlist / SOS install directory |
| TBD | MPV socket path |

## Services and Software
| Software | Purpose | Status |
|---|---|---|
| SOS (NOAA) | Dataset visualization on the sphere | TBD version |
| MPV | Ambient audio playback | TBD version |
| socat | Talks to the MPV socket | installed |
| Apache | HTTP facilitation server | TBD (see Documentation/HTTP server for facilitation control) |
| cron / systemd | Scheduled power cycle (1:00 AM off, 8:00 AM on) | TODO, see `Scripts/Cron job/todo.txt` |

## Facilitator Resets
The Beelink engine runs these over SSH as the `sos` user (key auth); see the HTTP Facilitation API in the root `README.md`.

| Item | Location / requirement |
|---|---|
| `sos_show_start.sh` | `~/sos-automation/` on the server; relaunches SOS and loads the playlist (SOS software reset) |
| `projector_reset.sh` | `Scripts/projector_reset.sh`, deployed to `~/projectors/` (power-cycle: off, cool-down, on) |
| Reboot permission | One-time: `sudo visudo -f /etc/sudoers.d/sos-reboot`, containing `sos ALL=(root) NOPASSWD: /usr/bin/systemctl reboot` |
| Facilitator page | `/var/www/sos/index.html` (source: `Documentation/HTTP server for facilitation control/sos.html`) |

Note: the SOS server is not set to start SOS at boot; `sos_show_start.sh` runs from cron at 8:00 AM, and the reboot reset runs it again once the server is back.

## Network
| Device | IP | Notes |
|---|---|---|
| SOS2 server | 10.10.51.87 | |
| Beelink (control PC) | TBD | Runs `sdc.py`, Windows |
| Raspberry Pi (Now Playing) | TBD | |
| Projectors PJ1-PJ4 | 10.0.0.10-13 | Separate 10.0.0.0/24 subnet; see `Components/Projector_PV710UL` |

## Known Issues / Troubleshooting
- Audio output and device reassignment: `Documentation/Troubleshooting/Audio/`
- Display 2 and boot errors: `Documentation/Troubleshooting/Monitor + Display/`
- Ambient audio issues: open, see root `README.md` TODO

## Commands to collect (run on SOS2, paste results into the TBD fields)
```bash
hostnamectl                 # hostname, OS, kernel, hardware
ip -brief addr              # IP addresses
lscpu | head -20; free -h   # CPU and RAM
df -h                       # disks
systemctl list-units --type=service --state=running
crontab -l
mpv --version | head -1
aplay -l                    # audio devices
xrandr                      # displays
```

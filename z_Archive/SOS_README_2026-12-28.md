# SOS Control System

**Science on a Sphere Control System** - A Python-based system for the NOAA Science on a Sphere installation at OMSI.

## Overview

This system provides synchronized control of:
-  **NOAA SOS Server** - Real-time communication with Science on a Sphere on-site server for front-end visualizations
-  **LibreOffice Impress** - Automated presentation navigation
-  **PyQt5 Overlays** - Progress bars and dual-language subtitles
-  **Remote Audio** - MPV playback with category-based ambient soundscapes
-  **Now Playing Display** - Raspberry Pi-based  information display for dataset collections
-  **(Pending) HTTP API** - Web-based facilitation controls

## Features

 **Caching** - Minimizes server queries for fast response times  
 **Dual-Language Subtitles** - English and Spanish side-by-side for custom movies  
 **Ambient Audio** - Category-based background music with smooth fades  
 **Facilitation Mode** - Quick mute/pause controls via web interface  
 **Progress Tracking** - Real-time progress bar with slide markers  
 **Automatic Recovery** - Self-healing SSH and MPV connections  

## Quick Start

### Prerequisites

- **Windows 10/11** (tested on Windows)
- **Python 3.8+**
- **LibreOffice 7.0+**
- **Network access** to SOS2 server (default: `\\sos2\AuxShare`)
- **SSH keys** configured for SOS2 server

### Running the System

```bash
cd main
python sdc.py
```

The system will:
1. Connect to SOS server and load current playlist
2. Sync cache if playlist has changed
3. Launch LibreOffice Impress with the presentation
4. Initialize MPV audio on remote server
5. Start monitoring for clip changes

Press `Ctrl+C` to stop gracefully.

## Project Structure

```
main/
├── sdc.py                      # Main entry point
├── engine.py                   # Core orchestration engine
├── cache_manager.py            # Playlist/metadata caching
├── pp_init.py, pp_access.py   # LibreOffice control
├── audio_init.py, audio_access.py  # Audio system
├── overlay_progressBar.py      # Progress bar overlay
├── overlay_subtitles.py        # Subtitle overlay
├── config/                     # Configuration system
│   ├── config.py               # Config management
│   ├── constants.py            # System constants
│   ├── settings.json.example   # Configuration template
│   └── .env.example            # Environment variables template
├── ref/                        # Reference data files
│   ├── SOS_datasets.csv        # Clip-to-slide mappings
│   └── audio/
│       └── audio-list.csv      # Audio category mappings
└── CODE_REVIEW.md              # Code organization review
```

## System Requirements

### Hardware
- **Control PC**: Beelink
- **SOS2 Server**: Ubuntu Linux (also hosts MPV for audio)
- **Raspberry Pi**: For Now Playing display

### Network
- All systems on same network
- SSH key authentication to SOS2 server
- Network share access to `\\sos2\AuxShare`

### Software
- Python 3.8+
- PyQt5 (for overlays)
- pywin32 (for COM automation)
- LibreOffice 7.0+ (for presentation control)
- MPV (on SOS2 server)
- socat (on SOS2 server)

## Usage

### Normal Operation

0. Run 'Start SOS' on SOS2's desktop
1. Start the system: `python sdc.py`
2. The system automatically monitors SOS for clip changes
3. Overlays appear/hide based on dataset type:
   - **Regular datasets**: Progress bar only
   - **Custom movies**: Progress bar + subtitles
   - **Credits**: Overlays hidden

### Debug Mode

Enable verbose logging in `config/settings.json`:

```json
{
  "debug": {
    "show_borders": true,
    "verbose_ssh": true,
    "verbose_mpv": true
  }
}
```

### Testing Utilities

Utility scripts in `../Utility Scripts/`:
- `1_test_connect.py` - Test SOS connection
- `3_query_metadata.py` - Query clip metadata
- `6_get_playlist_info.py` - View playlist structure
- `7_mpv_socket_test.py` - Test MPV audio
- `8_current_clip_info.py` - Check current clip

### HTTP Facilitation API

**Endpoints:**

```javascript
// Get system state (also polled by the facilitator page every 3 s)
POST / 
{
  "command": "GET_STATE"
}
// -> current_clip, current_title, volume, muted, audio_enabled,
//    reset: {state: "idle"|"running"|"error", target, mode, message}

// Get playlist
POST /
{
  "command": "GET_PLAYLIST"  
}

// Play specific dataset
POST /
{
  "command": "DATASET_PLAY",
  "clip_number": 5
}

// Navigation
POST /
{
  "command": "DATASET_NEXT"  // or DATASET_PREV
}

// Replay the current dataset on SOS and re-sync the B-link slides/overlays
POST /
{
  "command": "DATASET_RESTART"
}

// Volume control (returns volume and muted)
POST /
{
  "command": "VOLUME_CONTROL",
  "action": "UP"  // or "DOWN", "MUTE" (toggle)
}

// Resets. Returns {"status": "ok", "accepted": true} immediately and runs in the
// background; progress is reported in GET_STATE -> reset. Only one at a time.
POST /
{
  "command": "RESET",
  "target": "sos",       // "sos" | "blink" | "projectors" | "all"
  "mode": "software"     // "software" | "reboot" (sos and blink only)
}
// sos software:  graceful SOS shutdown, then ~/sos-automation/sos_show_start.sh full
// sos reboot:    graceful SOS shutdown, `sudo -n systemctl reboot`, wait, restart SOS, re-init MPV
// blink software: kill LibreOffice, relaunch `python sdc.py` via start_sdc.bat (C:\OMSI\App\main)
// blink reboot:  shutdown /r
// projectors:    ~/projectors/projector_reset.sh (off, cool-down, on; ~5 min)
// all:           projectors, then SOS server reboot, then B-link reboot (~10 min)

// Facilitation mode (pause and mute) - still supported by the engine, no longer used by the page
POST /
{
  "command": "FACILITATION_TOGGLE",
  "enable": true  // or false
}
```

**Facilitator page:** `Components/SOS_Server/Documentation/HTTP server for facilitation control/sos.html`, served by Apache from `/var/www/sos/index.html` on the SOS server. The engine address is the `ENGINE_IP` constant at the top of its script.

**Beelink setup for resets:** copy `main/*.py` and `main/start_sdc.bat` to `C:\OMSI\App\main`, and put a shortcut to `start_sdc.bat` in the Windows Startup folder so the engine returns after a reboot. The engine needs key-based SSH to the SOS server (already used for audio).
All responses return JSON:
```json
{
  "status": "ok",  // or "error"
  "message": "...",  // if error
  ... // additional response data
}
```

# TODO
## Power Cycle SOS 

Create cron job + boot up service to run python script (launch SOS, enable auto run)
1) At 1:00AM shut down
2) At 8:00 AM boot up, start bootup service

Follow [Venn Diagram's Setup Instructions] (https://github.com/OMSI-Dev/NatSci/tree/main/Climate%20Action%20Venn%20Diagram/Components/Beelink%20-%20Gameplay%20Display/Software) to setup system services. 

### Bootup Service 
- Start SOS with auto run 

## Facilitation mode
Create a desktop shortcut on SOS computer that launches python GUI message (SOS MUTED) with volume control, and unmute

## Solve ambient audio issues
Execute attempted fix 


## Move B-link to 'game' account
Make sure that it launches via 'game' account moving forward 

## Ensure power cycling
Will power cycling occur to what?
(YES) Pi
(?) Bee-link
(??) SOS server 

## NowPlaying Selector
Fix the active dataset display

## Change to sos demo account



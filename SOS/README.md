# SOS Control System

Keeps the OMSI Science on a Sphere exhibit in sync: the sphere, slides and subtitles, ambient audio, and the Now Playing display. Control it from the **Facilitator page**.

## Facilitator page

Open this page using the **primary SOS iPad**, found in the server cabinet.

| Section | Controls |
|---|---|
| **Dataset** | **Prev** / **Next** change dataset. **Restart** replays the current one and re-syncs slides. |
| **Volume** | **Mute** toggles ambient audio. **+** / **-** adjust the level. |
| **History** | Recent events and errors (errors in red). |

### Reset

Tap a row, then pick an option. One reset runs at a time; a banner shows progress.

| Reset | Takes |
|---|---|
| SOS: Restart software (**try first**) | ~1 min |
| SOS: Reboot machine | ~3 min |
| B-link: Restart software | ~1 min |
| B-link: Reboot machine | ~2 min |
| Projectors: Power-cycle | ~5 min |
| Reset all (press and hold) | ~10 min |

## Troubleshooting

Using the facilitation controls, first try to **reset** the troublesome machine.

If it's still unresponsive, try in order: **Restart** dataset, then **SOS** restart software, then **B-link** restart software, then **Reset all**.

If the page can't connect at all after a few minutes, reboot the Beelink or SOS server by power cycling; 

If the Beelink still doesn't connect, run `python sdc.py` in `C:\OMSI\App\main` using the RustDesk interface on the SOS server.

## Utility commands

Diagnostic scripts in `Components/SOS_Ring-Beelink/Utility Scripts/`. Run them with `python <script>` from any computer on the exhibit network, with SOS running and a playlist loaded.

| Script | Does |
|---|---|
| `1_test_connect.py` | Checks the SOS connection, shows the current clip |
| `8_current_clip_info.py` | Full metadata for the current clip |
| `6_get_playlist_info.py` | Playlist name, clip count, clip names |
| `3_query_metadata.py` | One metadata field for every clip |
| `4_playlist_all_metadata.py` | All metadata for every clip |
| `5_download_playlist_file.py` | Downloads a dataset's `playlist.sos` |
| `2_index_generate.py` | Builds a CSV index of all datasets (slow) |
| `7_mpv_socket_test.py` | Tests the audio player (needs an SSH key for SOS2) |
| `test_audio_debug.py` | Tests audio playback, volume, fades |
| `sos_stopwatch.py` | Times how long each clip plays |

## More

Technical docs: `Documentation/` and `Components/SOS_Server/SERVER_SPEC.md`. Previous full README: `../z_Archive/SOS_README_2026-12-28.md`.

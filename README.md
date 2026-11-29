# Steam Remote Play Flight Controls for X-Plane 12

This Windows x64 plugin maps an XInput controller's sticks to pitch, roll, and yaw through X-Plane's copilot flight-control inputs. It starts with control disabled each time X-Plane launches. Steam Input can continue to handle the trackpad independently.

## Install and check input

1. Close X-Plane. Extract the ZIP and copy the entire `RemotePlayControls` folder into `X-Plane 12/Resources/plugins/`. The binary should end up at `Resources/plugins/RemotePlayControls/64/win.xpl`.
2. Connect your Steam Controller to the streaming client. Launch X-Plane through its usual Steam entry using Remote Play. In the Steam Input layout, set both sticks to their corresponding gamepad joystick behaviors. Set the trackpad to **As Mouse** with a left-click binding.
3. In a flight, open **Plugins > Steam Remote Play Flight Controls > Log controller slots to Log.txt**. In `Log.txt` in the X-Plane installation folder, look for lines marked `[Steam Remote Play Flight Controls]`. To confirm which slot belongs to the streamed controller, run the diagnostic again while holding a stick off-center.
4. **Both controllers** activates automatically once at least one controller connects and all connected sticks are centered. To fly with one device, choose **Steam Deck** or **Controller**. Test pitch, roll, and yaw while parked. Use **Disable controls** to release the axes and stop automatic activation for the rest of the session.

The plugin uses its own slot selector under **Plugins**. X-Plane's native **Settings > Joystick** list still reflects the devices it detects. The selector uses fixed labels for XInput indices 0 (Steam Deck) and 1 (Controller). Steam assigns the actual devices. In earlier builds, the index now labeled Steam Deck was displayed as Slot 1. If neither entry shows changing stick values, the plugin has no analog input from those indices.

Choose **Both controllers** to accept input from both slots. For each flight axis, the stick farther from center wins. Either controller can activate the same saved button and trigger mappings. If one controller disconnects, the other keeps working. A controller that joins or reconnects must center its mapped axes before it takes effect.

## Map buttons and triggers

1. Open **Plugins > Steam Remote Play Flight Controls > Input mappings...**.
2. Press a button or pull a trigger to highlight its row. Click the row's current mapping to open its dropdown, then choose an action such as **Brakes (hold)**, **Landing gear toggle**, or **Flaps down one notch**. Choose **Unassigned** to clear a mapping.
3. Click **Done**. Mapped actions run when a controller slot is enabled. Button actions pause while the mapping window is open.

Scroll inside the dropdown or click **Up** and **Down** to find **Chase camera (Shift+8)**, **Reverse thrust toggle**, **Max reverse thrust (hold)**, **Map**, **Contact ATC**, **Zoom in**, and **Zoom out**. Reverse thrust behavior depends on the aircraft.

The short list also includes **Acknowledge master caution**, **Acknowledge master warning**, **Pan left/right** (move the camera sideways), and **Look up/down** (rotate the camera). The existing **Look left/right** actions rotate the camera.

Check **Show all X-Plane actions** to browse the command catalog. Open any mapping, click **Search**, and type a command name or part of its path. Spaces match path separators and underscores, so `master caution` finds `clear_master_caution`. Click **Unassigned** to clear a binding. Bindings are saved by command path, including commands specific to an aircraft or other add-on.

The live catalog uses X-Plane 12.1.4 or later and reads the simulator's local Web API. It includes commands registered by loaded add-ons. When the API is unavailable, the dropdown falls back to the installed built-in `Resources/plugins/Commands.txt` list. If X-Plane was launched with a custom Web API port, set `Port` in a `[Catalog]` section in the plugin's preferences file. The default is 8086.

Both triggers behave as buttons at half pull. Set them to gamepad triggers in Steam Input so X-Plane receives them through XInput. The same bindings apply to both controller slots and both stick modes. X-Plane saves them in `Output/preferences/Steam Remote Play Flight Controls.ini`.

### Rear grip buttons

1. In **X-Plane > Settings > Keyboard**, search for **Remote Play Grip**. Assign an unused key or chord to each of **L4**, **R4**, **L5**, and **R5** that you want to use.
2. In Steam Input's X-Plane layout, set each physical rear grip to send the same key or chord as a regular press.
3. In **Input mappings...**, click **[Gamepad]** to switch to **[Grips]**. Press a rear grip to verify its row lights up, then click the row and choose an action. Click **[Grips]** again to return to the regular gamepad inputs.

Rear grips arrive as X-Plane keyboard commands, since Steam's streamed XInput gamepad has no dedicated rear grip buttons.

The Windows binary was compiled against Laminar Research's SDK. A live Remote Play session and aircraft-specific compatibility require testing on your setup.

## Stick modes and mouse yoke

- **Mode 1 (default)** uses left-stick horizontal for yaw and the right stick for pitch and roll.
- **Mode 2** uses right-stick horizontal for yaw and the left stick for pitch and roll.

Yaw uses only the horizontal axis of its stick. Each launch starts in **Mode 1** with automatic activation for **Both controllers**. Changing modes in automatic mode waits for centered sticks. After manually selecting a controller, changing modes releases control until you select a controller again.

On the ground, the yaw stick feeds the pilot rudder input so aircraft that link rudder to nosewheel steering can use it for taxiing. Aircraft with custom tiller logic may require a cockpit or aircraft-specific option that links the tiller to yaw. The plugin releases the pilot yaw override at liftoff or when controls are disabled.

The plugin hides the mouse-yoke square while controller input is active. It uses X-Plane's PFC yoke setting and restores the prior value on release and before X-Plane saves preferences.

## Build from source

Extract the ZIP to a writable folder on 64-bit Windows. Open PowerShell in the extracted `RemotePlayControls` folder and run:

```powershell
.\build.ps1
```

The first build uses an internet connection and Windows' built-in `tar.exe`. The script downloads X-Plane Plugin SDK 4.2.0 and 64-bit w64devkit 2.11.0, verifies both SHA-256 hashes, and caches them in `.build-deps`. Subsequent builds reuse the cache. The resulting plugin is `64\win.xpl`. Close X-Plane before building directly into an installed plugin folder.

Use `-CacheDirectory` to choose a different cache or `-PluginPath` to write the binary elsewhere. If you already have the [X-Plane SDK](https://developer.x-plane.com/sdk/plugin-sdk-downloads/) and [w64devkit](https://github.com/skeeto/w64devkit/releases), pass their paths to skip the downloads. The SDK root should contain `CHeaders` and `Libraries`.

```powershell
.\build.ps1 -SdkPath C:\Path\To\SDK -Compiler C:\Path\To\w64devkit\bin\gcc.exe
```

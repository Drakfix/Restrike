# Changelog

The section of a version becomes the text of its GitHub release, which the launcher shows under Updates.

## 1.8.1

**Fixed:** Setup stopped with "5 generated file(s) do not match" for everyone with the USA disc (BCUS98119). (Issue 57)

The other versions are unchanged. This fix was tested by imitating the fault on another version, not with a USA disc. If Setup still stops, please attach the log to issue 57.

## 1.8.0

Photo Mode, a Lightning Storm you can steer, fixes for crashes, missions and physics, and a Setup that no longer needs Visual Studio.

**New:**

- **Photo Mode:** stop the world, fly the camera and take a picture without the HUD, with 17 filters, 19 frames and your own brightness, color
  and more. F2 opens it, or View + A on a controller (Select + Cross); the key hints at the start show it too. Trophies stay on. *By AletheiaXeno.* (Issue 50)
- **Steady Sound:** when a big fight is too much for the processor, the sound plays a little slower instead of breaking up into a buzz. On by
  default, in Settings > Game. *By AletheiaXeno.* (Issue 49)
- **Fire and Smoke:** how finely fire, smoke and explosions are drawn: Original, High (the default) or Very High. In Settings > Graphics >
  Effects, it changes while you play. Very High costs some speed next to big fires. (Issue 53)
- **Small dot instead of the aiming circle:** Settings > Controls > Aiming Circle. Like the circle, it is blue when your lightning reaches what you
  aim at and grey when it is too far away. (Issue 55)
- **Camera Follows Cole now works for controllers too:** switch it off and the view stays where you left it, while you run and after aiming. Until
  now it was only for the mouse. In Settings > Controls. (Issue 55)
- **Steer the Lightning Storm,** as on the PS3: tilt your DualSense or DualShock 4 left and right while the storm runs. With any other
  controller use the left stick, on the keyboard A and D. Until now it always went straight ahead. The right stick and the mouse turn the camera as
  before. Tilting was tested with a simulated controller only, so tell us how a real one feels. (Issue 52)
- **Faster in wide views:** 5 to 11 % more frames in our measurements, most with Detail Distance turned up. From the newest version of dombom645's inFAMOUSreborn-tuned.
- **Minimized, the game rests:** it goes on with its sound, but at 30 FPS, so your graphics card gets a break. *By dombom645.*

**Fixed:**

- **"The Arrest": the man hanging from the lamppost was missing** until you died and tried again. It happened with Detailed City Blocks set
  higher than 8: his part of the city was there before the mission began, and did not notice it had started. (Issue 56)
- **Crash in very heavy fights,** seen in the evil side mission "Titanic Beatdown": the game could read old drawing orders from memory it
  should have skipped. *Found and fixed by AletheiaXeno.* (Issue 49)
- **Crash when a video starts or ends,** in a menu or on a TV in the city: two parts of the game could count its users at the same moment and
  one count got lost. *Found and fixed by dombom645.*
- **Crash when Cole flies extremely fast** past many ledges: the game's list of edges to grab could overflow. *Fixed by dombom645.*
- **Low frame rate for several seconds after changing the resolution.** *Fixed by dombom645.*
- **Freezes of 5 seconds, again and again, on processors with 4 threads,** seen in the mission "The Escape": with a crowd around, four parts
  of the game kept all four threads busy just waiting, and the part they waited for never got its turn.
- **Blocky fire, smoke and explosions above 720p:** the game draws them into a small picture and stretches it over the screen, at 4K more than
  7 times. That picture now grows with the resolution. At 720p nothing changes.
- **Cole thrown into the sky at a roof edge:** running over the edge of a roof could still fling him far higher than a jump when your PC runs
  faster than the PS3 did. An earlier version stopped single pushes; now several in a row cannot add up either. (Issue 51)
- **Wrong sky after the time of day changes:** the opening shows its red storm clouds again instead of the dark blue night sky, and loading
  a save from another time of day no longer leaves the old sky up. Found and fixed by dombom645.
- **"Hunt for the Ray Sphere" at high frame rates:** hits make the helicopter swing as they did on the PS3. At 240 FPS it swung more
  than twice as fast.
- **Enemies, turrets and the first mission at high frame rates:** some things happened once per frame, so they came more often the faster
  your PC was. They now go at the PS3's pace at any frame rate:
  - Enemies find a half hidden Cole as slowly as on the PS3. At 240 FPS they looked for him 8 times as often.
  - Turrets spread their shots and choose their targets as on the PS3, instead of aiming better at high frame rates.
  - The first mission's burns: one that takes 17 health at 30 FPS took 142 at 240 FPS.
  - People in the street change what they look at less hectically.

  Found by SamiEnazi, in their own port of the game.
- **The strap ends on Cole's back at high frame rates:** they swing as calmly as on the PS3, not several times as fast. *By dombom645.*
- **Crash in the fight with Alden,** and anywhere else where something Cole drains is destroyed at that moment. The original game has this
  fault too. Found by SamiEnazi, in their own port of the game.
- **Shock grenades and other lightning above 30 FPS:** a shock grenade is a round ball of lightning again, as on the PS3. Long strands stood
  upright on it, at 60 FPS already. (Issue 47)
- **Smoke and other particles at high frame rates:** they drift and turn at the PS3's speed. At 240 FPS slow ones turned up to twice as fast
  one way and too slowly the other. Also found by SamiEnazi.
- **Watch Movies is back in the pause menu:** it disappeared with the first dead drop, and during missions Dead Drops went too. The game's own
  entries always stay now. When the list is full, Quit Game (and during a mission Settings) moves to the line below, next to Trophies:
  Square or X, or Q on the keyboard. (Issue 44)
- **Bloom off no longer dims the lights:** signs, lamps and windows stay as bright as before, only the glow around them goes. (Issue 45)

**Setup:**

- **Visual Studio is no longer needed:** if it isn't on your PC, Setup downloads only the parts that build the game. That is about 200 MB
  instead of a few GB, it stays in Restrike's folder, and Windows doesn't ask for permission. It is the same compiler as before.
  The idea comes from SamiEnazi's port.
- **Setup works in folders with accents in their name:** it used to fail at the very end, also when only the Windows user name has one,
  like José.
- **One more European disc:** Setup accepts BCES00591, the Polish release. Its program should be the same as that of BCES00220, and Setup
  checks that. It has not been tried with a real disc yet.

## 1.7.1

Cutscenes without torn pictures, steadier sound on small CPUs, a switch for bloom, and the window and mouse pointer behave.

**Fixed:**

- **Stuttering sound, repeated speech and freezes of several seconds on PCs with few CPU threads:** some of the game's helper threads kept
  a whole CPU busy while they waited for a file, and the threads that read the file did not get their turn. They now sleep while they
  wait, which also leaves more of a small CPU for the game itself.
- **Torn pictures in the intro and the other film cutscenes** above 30 FPS, with VSync on or off
  ([issue 38](https://github.com/Drakfix/Restrike/issues/38)): the game showed a picture while it was still being unpacked. Now only
  finished pictures are shown.
- **Shadows of cars inside the freeway tunnel** in the mission "Mind Games" ([issue 42](https://github.com/Drakfix/Restrike/issues/42)):
  streets cast no shadow in this game, so the cars on the street above threw theirs through the tunnel's roof onto the road. What stands
  above the tunnel no longer casts shadows into it. Shadows inside the tunnel and up on the street are as before.
- **Moving and resizing the window** works while playing with the mouse: hold Alt to get the pointer, take the window's frame, and mouse
  look stays off until you are back inside ([issue 39](https://github.com/Drakfix/Restrike/issues/39)).
- **Playing with a controller**, the mouse pointer no longer jumps to the middle of the screen after cutscenes, the map or the pause
  menu. It stays where you left it, hidden until you move the mouse ([issue 41](https://github.com/Drakfix/Restrike/issues/41)).

**Settings:**

- **Bloom** (Settings > Graphics > Effects): turn it off to remove the glow around lamps, signs and other bright things. Works right
  away. Asked for, and the effect found, by ResPulse ([issue 22](https://github.com/Drakfix/Restrike/issues/22)).
- **NVIDIA DLSS / DLAA** and **AMD FSR** are now also listed in the game's menu when they are not installed, with a line that says where to
  add them ([issue 40](https://github.com/Drakfix/Restrike/issues/40)).

## 1.7.0

Mouse look and aiming are rebuilt, parts of the picture can be switched off, and trains, shots and broken pieces are right at high frame rates.

**Mouse and camera:**

- **Mouse look rebuilt:** the view now follows your hand exactly. Before, it could not turn faster than about 400 degrees a second,
  so quick turns were cut short, and turning sideways was much faster than looking up and down. Now the same movement always turns
  the view by the same angle, at any speed and any frame rate.
- **Aiming with the mouse** is no longer slowed down and pulled aside by the aim assist. Controllers keep it.
- **The view stays where you left it** when you start or stop aiming. Before, it swung back to a middle height after every aim.
- **The camera lesson at the start of the story** is safe with a fast mouse: the view stops when you have found what it asks for.
- **Clicks and keys** reach the game sooner: they are now read every 4 ms instead of every 16 ms.
- **Mouse Speed** and **Aim Mouse Speed** are now in per cent, from 10% to 1000%. Mouse Speed starts again at 100%, because the old
  numbers have no equal. If you had changed the aim speed, it is carried over. If not, aiming is now about half as fast as before.
- **Camera Follows Cole** (Settings > Controls): turn it off and the view no longer turns back behind Cole when the mouse rests.

**Picture:**

- **Three new switches** under Settings > Graphics > Effects, all on as before until you change them
  ([issue 22](https://github.com/Drakfix/Restrike/issues/22), effects found by ResPulse):
  - **Distance Fog:** off shows the far city clearly, and also where it ends.
  - **Colour Filter:** off keeps full colour instead of the washed-out look.
  - **Cutscene Black Bars:** off removes the strips at the top and bottom; button hints stay.
- **Pause screen:** the large name at the top is gone.
- **Cheats on screen:** the line at the top that listed your cheats is gone. While a cheat stays on, only a faint "CHEATS ON" shows
  in the lower left corner ([issue 19](https://github.com/Drakfix/Restrike/issues/19)).

**Fixed at high frame rates** (all three found by [SamiEnazi's port](https://github.com/SamiEnazi/infamous-port)):

- **Trains:** a train that had stopped did not start again above about 100 FPS. Now it does.
- **Aiming:** a shot takes into account what was near your aim a moment before. Above about 100 FPS that moment was too short.
- **Broken pieces:** pieces of broken things hit each other too early and flew apart too hard.

**Setup and updates:**

- **One more European disc:** Setup accepts BCES00609, the Russian-dubbed release. It has the same program as BCES00220.
  Found and added to [inFAMOUSreborn](https://github.com/whompay/inFAMOUSreborn) by Roman Barlos.
- **Updates:** a large update could stop with "arrived damaged" if it changed one of the port's script files. Fixed with
  [whompay](https://github.com/whompay)'s fix from [inFAMOUSreborn](https://github.com/whompay/inFAMOUSreborn).

## 1.6.0

The newest work of dombom645's Tuned (test version 5.5) is in, and four bugs are fixed.

**New from Tuned, all by [dombom645](https://github.com/dombom645):**

- **TV broadcasts in the corner:** the news and the TV Jacker also play in the top right corner while they run on a TV near Cole,
  with clear sound and English subtitles. Ads and cartoons stay on the TVs. Settings > Game > TV Broadcasts turns it off.
- **Sharper HUD, menus and maps with DLSS and FSR:** they are now drawn at the full output resolution. The maps are drawn at a higher
  resolution too, and their symbols were redrawn in the original look (Settings > Graphics > Map Icons).
- **Freeze in the Warren fixed:** with more than 8 detailed city blocks the game could stop in the middle of the Warren.
- **Also fixed:** the big map moved too fast at high frame rates, dirt and posters flickered on walls and floors, the frame rate
  dropped when a part of the city was unloaded, and some cutscenes had no anti-aliasing with DLSS.
- **Speed:** 25 more functions of the main thread were rewritten by hand.
- **Parkour Grab Search** (Settings > Game): how often the game looks for something to grab in the air. Every frame, as before, unless
  you change it.

**Fixed in Restrike:**

- **Flickering plane fixed:** the plane that flies low over Zeke's roof in the first mission no longer flickers. Skip Covered Scenery
  now never hides anything that moves.
- **Missing helicopter fixed:** in "Hunt for the Ray Sphere" the helicopter could be missing at high frame rates, so the mission could not
  go on. It now swings the same at any frame rate.
- **Skipped shockwave fixed:** with more than 8 detailed city blocks, the first mission could skip the shockwave in the parking lot where
  Zeke's gun lies under a car. The mission's list of cars was too short for the bigger city.
- **Russian message boxes fixed:** they showed blanks instead of Russian letters. The letters come from the game's own Russian font.

## 1.5.3

Fixes for Setup: two problems that stopped it on some PCs although nothing was wrong with the game copy or Visual Studio.

- **"Could not run VsDevCmd.bat":** Setup failed, or tried to install Visual Studio again, if the PC's PATH setting had a quote
  in it or was very long. Setup no longer depends on that setting, and if Visual Studio itself fails, it now shows the reason.
- **"This copy was changed or updated" with a good copy:** if the unlocked program file (EBOOT.elf) of another version of the game
  was used once, Setup kept it and refused every copy after that. It now checks that the file belongs to your version, replaces
  a wrong one, and tells you before the long copy if you picked the wrong one.
- **RecompLauncher:** a problem report for a game that is not built yet now includes the end of the last setup.

## 1.5.2

The PS3 trophies now unlock as achievements in RecompLauncher, and Setup also works on drives that are not NTFS.

**Big thanks to [AletheiaXeno](https://github.com/AletheiaXeno)**, who wrote the RecompLauncher achievements, the cheat and changed-file protection,
the Trophies page and the Vibration setting.

- **RecompLauncher achievements:** the game's own 49 trophies now unlock in RecompLauncher when you start the game from there.
  Trophies you already earned in this copy are passed on too. *By AletheiaXeno.*
- **Cheats and trophies:** using anything in the cheats menu turns trophies off until the next start, and so does loading a save
  made after cheating. When started from RecompLauncher, the game also looks for known cheat programs by name, only on your PC.
  *By AletheiaXeno.*
- **Changed game files and trophies:** when started from RecompLauncher, trophies stay off if the data of the European version was
  modified, or if the mods folder holds anything that can change the game. Picture mods are fine; the Mods tab says so too.
  *By AletheiaXeno.*
- **Trophies page:** press Triangle (Y on an Xbox controller) or T in the pause menu to see what you have unlocked and what is
  still missing, with the game's own icons from your copy. It also works without RecompLauncher, and is in English only for now.
  *By AletheiaXeno; we moved it to the pause menu.*
- **Vibration** can be turned off in Settings > Controls and in the launcher. *By AletheiaXeno.*
- **exFAT and FAT32 drives (experimental):** Setup no longer stops on a drive that is not NTFS. It copies your game into the
  install folder there, which takes about 9 GB more. Your own game folder is not changed.
- **High frame rates:** fixed sound fades that stood still above 120 FPS. On the European version, also fixed a freeze that could
  happen above 300 FPS; the USA versions don't have that fix yet.

## 1.5.1

The city is no longer too bright, and explosions no longer crackle from being too loud.

- **Lighting fixed.** Scenes above ground were much brighter than on the PS3, with washed out colours. In the places we compared,
  the brightness is now within about 3% of the PS3 version running in an emulator.
- **If you turned Brightness, Contrast or Saturation down to make up for it,** set them back to 100
  (Settings > Display), or the picture will now be too dark.
- **Clean sound in loud scenes.** When many loud sounds came together, such as explosions close to you, everything above full
  volume was cut off, which crackled. The game now turns the volume down smoothly for a moment instead. On slower PCs, sound can
  still break up when the game cannot keep up.
- **RecompLauncher:** Free Up Space no longer offers to delete a game folder you picked yourself. The game needs that folder to
  start. Thanks to Xarishark for finding and fixing this.

## 1.5.0

A new save and load screen, no more stretched picture, and experimental support for ultrawide and other screen shapes.

- **New save and load screen** in the look of the other menus: your saves on the left, everything about the chosen one on the
  right, with reputation, completion, powers, districts, dead drops, blast shards and stunts at a glance. Blue for a good Cole,
  red for an evil one.
- Overwriting and deleting ask first, with "No" chosen. Deleted saves still move to a folder instead of being lost.
- Korean and Chinese keep the save page inside the game's own menu.
- **No more stretched picture.** On screens that are not 16:9 (ultrawide, 16:10, 5:4) the picture keeps its shape, with black
  bars around it.
- **Gigawatt Blades:** if you own this DLC, add your file on the launcher's Mods & DLC page, or drop it onto the window.

EXPERIMENTAL, off at first:

- **Aspect Ratio** (Settings > Display): 5:4, 4:3, 3:2, 16:10, 21:9 or 32:9, so the game fills your screen without black bars.
  Wider pictures show more of the city at the sides, higher ones more above and below. It takes effect at the next start and
  costs graphics card time.
- **HUD Position:** health, map and texts in the middle, at the edges of the screen, or stretched.

**Please note:** these shapes were only tried on a 16:9 monitor, in parts of the game. Nobody has played the whole game with them
on a real ultrawide or 16:10 screen yet, so some scenes may look wrong. If you find one, please open an issue with a picture and
your screen's resolution. Setting Aspect Ratio back to 16:9 gives you the normal picture with black bars.

The placing of the HUD on wide screens is boingusoalgo's work, from
[their fork](https://github.com/boingusoalgo/inFAMOUSreborn-oalgo).

## 1.4.0

New menus, controller shortcuts, and dombom645's newest version with higher frame rates.

New in the menus:

- **New settings and cheats menus** with their own artwork, better sorted and easier to read. You still see the game behind them.
- **Controller shortcuts:** hold **View** (Select, Share, Create or Minus on other controllers) and press **Y** (Triangle) for the
  settings, **X** (Square) for the cheats or **B** (Circle) for the frame rate. View alone still opens the map, when you let go
  of it.
- **Button pictures follow what you use:** the menus, the skip prompt and the save list show keys or the buttons of your controller.
- **A hint at the start** shows which keys or buttons open the menus. You can turn it off with **Key Hints at Start**.
- **Cheats are off at first.** If you use them, turn on **Settings > Game > Cheats** after this update.
- **Test keys are off at first.** F2 to F9 no longer change the picture by accident. **Test Keys** brings them back.
- **Frame Generation is gone.** DLSS, DLAA and FSR 3 upscaling stay.

From dombom645's version:

- **Higher frame rates and fewer stutters.** At the same city detail we measured 5% more than 1.3.0 in one place. On
  dombom645's PC, 4K with DLSS or DLAA gained 14 to 22%.
- **Detailed City Blocks:** up to 16 blocks around you in full detail instead of 8. This costs frame rate.
- **Skip Covered Scenery:** scenery that stands fully behind buildings is not drawn.
- **Low Latency** setting, with NVIDIA Reflex on cards that have it, and more even frames with a frame rate limit.
- **Saving and loading inside the game's own menu.** A save is only replaced once the new one is complete, and deleted saves
  move to a folder instead of being lost.
- **Continue loads the newest save**, also when that is not an autosave.
- **With more than one controller**, the game listens to the one you use.

Fixes:

- **No more pink line around movies** (issue 17).
- **Controller, keyboard and mouse work from the first moment.** On some PCs the game ignored them for the first 30 seconds.
- **Repair and adding DLSS or FSR** could put older files back over an updated installation (fix by dombom645).

Tested in the game with the European version and the USA PlayStation Store version. The USA disc was not tested with this version.

## 1.3.0

Three new picture settings under Settings > Graphics. All are off at first, can be changed while you play, and cost a little
graphics card time.

- **Ambient Occlusion:** soft shade in corners and where things touch, so people and cars stand on the ground.
- **Bounced Light:** lit walls, streets and signs cast some of their colour on what is near them.
- **Sun Glow:** the sky shines past the edges of buildings when you look towards the sun.

Fixes:

- **The music at the start of the game** no longer stays silent or far too quiet at high frame rates (issue 2).
- **Crash report:** if the game crashes, the log now says where. If that happens to you, please send us `play.err.log`
  (issue 6; the cause of that crash is not found yet).
- **Setup with an older Visual Studio 2022:** a change that should stop the build from failing with "duplicate symbol"
  (issue 16). We could not try it with such an old version. If it still fails, update Visual Studio 2022.

The new picture settings and the music fix were tested in the game with the European version.

## 1.2.4

- **AMD FSR 3 looks better:** less grain while the camera turns, and people keep clean outlines while they move. Tested on
  an NVIDIA RTX 4060 only; if it looks wrong on your AMD or Intel card, please report it.
- **Anti-Aliasing works:** FXAA and SMAA now change the picture as soon as you choose them in the game.
- **DLSS and FSR settings from versions before 1.2.2** are carried over instead of being switched off.
- **Swapped trigger buttons:** the matching button pictures now also arrive with an update, not only with a new install.
- **Smoother minimap:** it no longer turns in steps in some camera directions (fix by dombom645).
- **Less graphics card work at high resolutions:** a check that copied the whole picture every ninth frame now copies only a
  few lines of it (fix by dombom645).
- **Autosaves** get the right name on every PC, and **PCs with 24 CPU threads** use the right thread setup again.

## 1.2.3

- **Aim and Shoot with triggers:** swap L1/R1 with L2/R2 (**Aim and Shoot** under Settings > Controls) with matching
  swapped controller button icons across prompts, tutorials and menus.
- **Anti-Aliasing, DLSS and AMD FSR 3 / 4:** separate **Anti-Aliasing** (FXAA / SMAA presets), **NVIDIA DLSS** and
  **AMD FSR 3 / 4** controls under Settings > Video, replacing FSR 1.0 with SMAA.
- **Colour correction:** live **Brightness**, **Contrast** and **Saturation** sliders under Settings > Video.
- **Keyboard and mouse improvements:** expanded **Mouse Speed** and **Aim Mouse Speed** to 11-step sliders for high-DPI
  mice, fixed Native mouse high-FPS speed scaling and opening camera tutorial support, and raised keyboard walk deflection
  so aiming strafe and quick aim-release stay responsive.
- **Autosave and 20-CPU stability fixes:** fixed a double-translated autosave path crash when guest memory maps below
  4 GB, and fixed stuttering / audio convoying on 20-thread CPUs.

## 1.2.2

- **Save and load list, and autosave backups:** pick saves in-game from an on-screen list sorted newest first, keep older
  autosaves in backup folders (**Autosaves Kept** under Settings > General), and protect saves with safer writes.
- **Native mouse camera:** direct mouse look without stick feel or aiming momentum, plus **Mouse Look**,
  **Aim Mouse Speed** (default 4), and **Invert Mouse Y** under Settings > Controls.
- **Master Volume and controller slot support:** adjust overall game volume under Settings > General, and play with a
  controller connected to any active slot (not just slot 1).
- **Longer session stability:** detached game threads are now cleaned up properly instead of exhausting the thread table.

## 1.2.1

- **Cutscenes are no longer skipped in the USA versions.** The game often gave up on a cutscene before it could start, and
  went on as if it had ended. Tested with the PlayStation Store version. The USA disc has the same fix, not tested yet.
- **Setup can now add missing parts to an existing Visual Studio 2022.** It passed the installation folder on
  incorrectly, and stopped with "the Visual Studio installer did not finish (exit code 1)".

## 1.2.0

Brings in a newer version of inFAMOUSreborn Tuned by dombom645, and our own fixes.

**New, from dombom645**

- **Button icons for your controller:** DualShock 3 and 4, DualSense, Xbox 360, One and Series, and Switch Pro. The game picks
  them by itself, or you choose under Settings > Controls.
- **A clearer picture with DLSS, DLAA and FSR 3:** cars, people and the train no longer turn into haze far away. Pedestrians are
  no longer transparent at a distance, and trash on the water no longer flashes black.
- **Triple buffering,** with double as an option under Settings > Video.
- **The USA disc** (BCUS98119) can be installed. It has never been tried with Restrike, so please report whether it works.
- **Fixes** for the frame rate limit, the camera after aiming, and flickering shadows of whole buildings at long distances.

**Fixed in Restrike**

- **The picture no longer freezes at a high detail distance.** In very busy views, like the one after the bridge riot at 3x,
  the game ran out of room for its drawing commands and showed no new picture for seconds. It has twice the room now.
- **No more green or wrong textures** on some starts, which stayed until you closed the game.
- **The autosave notice always appears inside the game.** The USA PlayStation Store version sometimes opened it as a Windows
  message box, which held the game up until you pressed OK.

**Launcher and Setup**

- **A new background** for when the picture from your own copy of the game is not there: a storm over a city, in the colour you
  chose.

## 1.1.0

- **Works with RecompLauncher:** install, set up, update and play Restrike from [RecompLauncher](https://recomplauncher.com).
  Every release now has a zip for it. It brings its own Python, shows all settings on the game's page and keeps saves,
  settings and logs in one folder.
- **Setup no longer writes into your game folder.** If you had installed from a folder and then chose a disc image, the
  image was unpacked into that folder.
- **Repair brings back damaged or missing game code.** It stopped with an error before.
- **Setup recovers from a power cut.** If the PC went off while the game was being built, Setup could refuse to go on.

Nothing changes in the game itself.

## 1.0.0

The first release. Built on inFAMOUSreborn Tuned by dombom645, which is based on inFAMOUSreborn by whompay.

- **New launcher:** play, settings, mods, saves, updates and repair in one window, with mouse, keyboard or controller.
- **New Setup:** one page and one button. It installs the free tools it needs by itself.
- **Updates in the launcher:** see what is new and how long it takes before you start. You can go back to the previous version.
- **USA PlayStation Store version:** `NPUA80480` works besides the European disc. It is new and less tested.
- **Lower input delay** (off by default), fewer freezes when something new appears, and a smoother forward roll.
- **High detail distances** no longer make objects blink.
- **DLSS, DLAA and FSR 3 with one button:** press Add under Settings > Video, or tick them in Setup.
- Everything from Tuned: much higher frame rates, picture mods, save backups, more graphics options, FSR 1.0.

<!--
HOW TO (delete nothing; this comment is dropped when the release is cut):
1. Write what changed in plain English, one short line each, for the people who play and run the cabinet. No commit ids, file names or code words.
2. Keep it to 3 to 8 bullets, most important first. Say what a player or staff member will notice, not how it was built.
3. Replace every "WRITE ME" line. The release script refuses to run while one is left (delete this whole file to fall back to the commit list).
4. Cut the release with windows\Release-Arcade.ps1. The text below becomes release_notes.md; the cabinet shows it under WHAT'S NEW in Settings.
5. After publishing, move this file to release_notes\<tag>.md and put the template back as next.md.
-->
## What's new

- Controls are the same on every screen: Button 1 confirms and Button 2 goes back. On a crash, Button 1 flies again after a short pause and Button 2 returns to the title.
- Planes now climb when you pull the stick back (Down) and dive when you push it forward. On the briefing, Button 3 (C) reverses this for your session, and the screen shows which way climbs.
- LANTERN and WREN fly faster and have their own boost: hold Button 3 (C) while moving. The meter recharges after use.
- The finale scan code can now include joystick directions as well as buttons.
- Results now add up to the in-flight score, with a breakdown of every point, even after a crash or time-out.
- Easier to read: mission select shows aircraft and place together, dark aircraft stand out more, gate distances are larger, and empty leaderboards invite the first record.
- Smoother flying: safer starts with a shorter retry wait, pickups that match their glowing spheres, Free Fly copters starting low among city buildings, new braking sounds per aircraft, and Button 1 skips a repeat globe dive.
- A new Wall video loop and a cleaner title screen (smaller leaderboard and logos, shorter Settings hint), with a small version and build date on the boot screen, Wall, attract demo and Settings.

## Known limits / not yet checked

- None of these changes has been tried on the cabinet yet. They were built and checked on a desktop PC only.
- Two-player Versus and the new sounds were not played through or listened to in the packaged test.

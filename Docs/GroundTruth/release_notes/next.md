<!--
HOW TO (delete nothing; this comment is dropped when the release is cut):
1. Write what changed in plain English, one short line each, for the people who play and run the cabinet. No commit ids, file names or code words.
2. Keep it to 3 to 8 bullets, most important first. Say what a player or staff member will notice, not how it was built.
3. Replace every "WRITE ME" line. The release script refuses to run while one is left (delete this whole file to fall back to the commit list).
4. Cut the release with windows\Release-Arcade.ps1. The text below becomes release_notes.md; the cabinet shows it under WHAT'S NEW in Settings.
5. After publishing, move this file to release_notes\<tag>.md and put the template back as next.md.
-->
## What's new

- Versus now uses a split screen: each pilot gets their own view with P1 / P2 tags, a 3-2-1 countdown before the start, and its own Versus loading screen. Two-player is new and has only had short checks.
- Water has been rewritten: seas and coasts look much better over the globe and in Free Fly.
- Settings open from the gear button on the Wall, the menus and the aircraft picker, or with START + COIN.
- Missions are shorter (about two minutes start to finish). Old scores are not comparable with new ones.
- ANTIPODE unlocks with the day's play and gets a short flourish when it does. Every aircraft now has a short story (bio) in the picker.
- The Free Fly loading screen shows a FREE FLY label and the progress bar over the place's clip.
- Copters start low among the buildings in six Free Fly cities, including Philadelphia and New York. If a street-level start can't be verified as clear, the copter starts above the skyline instead. Plane starts are unchanged.
- The version number is shown on the boot screen and on the Wall.
- New PETREL engine sound.
- Staff: the updater no longer treats "not modified" (304) answers as an error. A watchdog restarts the game on its own if it stops responding or crashes. A guard fixes a rare crash on bad name data.

## Known limits / not yet checked

- Versus: map tiles disappearing in two-player is not proven fixed. Whether player 2 can see player 1's gates was not seen. No full timed Versus round has been played through.
- Audio (including the new PETREL sound) was not listened to in the packaged test.
- Settings by the gear button and by START + COIN was not opened in the packaged test.
- The version label was only seen as "-dev" in a local package.

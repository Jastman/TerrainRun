<!--
HOW TO (delete nothing; this comment is dropped when the release is cut):
1. Write what changed in plain English, one short line each, for the people who play and run the cabinet. No commit ids, file names or code words.
2. Keep it to 3 to 8 bullets, most important first. Say what a player or staff member will notice, not how it was built.
3. Replace every "WRITE ME" line. The release script refuses to run while one is left (delete this whole file to fall back to the commit list).
4. Cut the release with windows\Release-Arcade.ps1. The text below becomes release_notes.md; the cabinet shows it under WHAT'S NEW in Settings.
5. After publishing, move this file to release_notes\<tag>.md and put the template back as next.md.
-->
## What's new

- Fix for missing terrain: the install now puts the Cesium token where the game looks for it, so Zion, NYC and the other places no longer come up as ocean. The game also logs whether it found a token.
- New Versus mode (first version): two players race the same course, score gates, and can sabotage each other with power-ups. Best of three rounds. It has not been played through a full round yet.
- The finale scan now uses round cabinet buttons, and the briefing screen's Easy / Normal / Hard picker is clearer.
- Gates now have a bullseye ring showing the center, and there are more floating power-ups.
- The usage stats now upload to the working public address.

<!--
HOW TO (delete nothing; this comment is dropped when the release is cut):
1. Write what changed in plain English, one short line each, for the people who play and run the cabinet. No commit ids, file names or code words.
2. Keep it to 3 to 8 bullets, most important first. Say what a player or staff member will notice, not how it was built.
3. Replace every "WRITE ME" line. The release script refuses to run while one is left (delete this whole file to fall back to the commit list).
4. Cut the release with windows\Release-Arcade.ps1. The text below becomes release_notes.md; the cabinet shows it under WHAT'S NEW in Settings.
5. After publishing, move this file to release_notes\<tag>.md and put the template back as next.md.
-->
## What's new

- Fixed: on some networks the terrain never appeared (only ocean). The game now carries its own list of trusted web certificates, so it can reach the map service.
- Staff: if a cabinet's network still blocks the map service, the launcher can take extra certificates or a relaxed security setting from the Tokens folder (see the install notes).

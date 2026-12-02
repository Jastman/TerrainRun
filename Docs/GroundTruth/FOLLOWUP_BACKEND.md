# Ground Truth: the personalized follow-up (QR page and email), backend first

Added 2026-11-09 by the main session. Input to the orchestrator's plan. Nothing here is built.

## What Jake asked

"g need help with QR code piece, that can come last. lets build backend for it tho. lead gen booth will have badge scanner, but this personalized follow-up we've planned would be a major win."

So: build the backend now, because it needs no Unreal build and can run in parallel. The QR code on the screen comes last. The badge scanner stays the lead system of record; the follow-up is the extra that ties a visitor to what they flew and saw.

## Principles

- **Never blocks the booth.** The game works with no network. The booth saves each flight locally and uploads later, retrying until accepted. Writes are idempotent by flight ID.
- **Truthful.** The page and email list only what ran in that flight, from the capability log (`SHOWCASE_THREAD.md`).
- **No personal data in URLs.** The QR holds a random short code, not a name, email or score.
- **Consent before email.** The visitor opts in on their own phone. A badge scan alone is not consent for this email.
- **Data minimization.** Store what the follow-up needs, set a retention period, support deletion on request.

## Reuse what exists

The old project already has two tools that fit (`Tools/LeaderboardService`, `Tools/LeaderboardEmail`):

- **LeaderboardService:** a small self-hosted HTTP service, Python standard library plus SQLite, with a Dockerfile. Offline-first clients, idempotent by `playId`, booth key and admin key read from environment variables, never from files or flags. Its `API.md` is the contract. Logs contain no emails, keys or bodies.
- **LeaderboardEmail:** local-first, no email is sent by the tool. It writes a HubSpot contacts-import CSV (optional API sync, off by default), with UTM links and CAN-SPAM placeholders (mailing address, unsubscribe URL). Copy is marked as a draft needing marketing review.

Build the new service as a fork or sibling (for example under a new `Tools/GroundTruthService/`), not by editing the old tools, which Copilot is working on.

## Shape

```
Booth machine (Unreal)  --HTTPS + booth key, outbox + retry-->  Service (API + SQLite + static pages)
Visitor phone  --QR--> https://<host>/f/<code>  --> landing page  --consent form--> email queue --> HubSpot or mail provider
Staff laptop  --admin key--> exports, hide, delete, stats
```

### Data

- **Flight** (public part): code, aircraft, mission, duration, seen time, rank on that aircraft's board, capability log, a compressed track (about 100 points), card images (the four recap pictures), created time.
- **Visitor** (only after consent): email, optional name and company, consent text version and time, source flight code, unsubscribe state. Kept separate from flights.
- **Join to badge scans:** after the show, join on email in HubSpot. We do not integrate with the show's lead-retrieval system. Ask show services what the badge code contains and whether capturing it ourselves is allowed by the show's terms before planning anything around it.

### Interfaces

- `POST /v1/flights` (booth key): upload one flight. Returns the code. Idempotent by `flightId`.
- `GET /f/<code>`: the landing page. `GET /v1/flights/<code>/public`: the public flight data, with no personal data.
- `POST /v1/flights/<code>/follow`: the consent form (email, optional name and company, consent checkbox, a hidden honeypot field). Rate limited. Sends nothing until validated.
- Admin routes: export, delete a visitor or a flight, stats, health.

### Codes and the QR

- Random 8 to 10 character base32 code, one per flight, valid about 30 days. Unguessable; no sequence.
- The booth shows the short URL as text from day one. The QR image is the last thing built (scene 06B), after the backend and the page work.
- If the booth is offline at the end of a flight, the screen still shows the code. The page says "your flight is being prepared" until the upload lands.

### The page and the email

- **Landing page (scene 06C):** static HTML plus one JSON fetch. Their flight, the four capability sections generated from the log, a consent form for the email, a "talk to us" link. Replay in the browser is a stretch; the fallback is a map and stats with the replay emailed after the show.
- **Email:** the same content as a HubSpot marketing email with personalization tokens filled from the flight, sent after consent. Preferred over building mail sending ourselves, because the existing tool already targets HubSpot and marketing review, unsubscribe and CAN-SPAM handling live there. If HubSpot cannot be used, a transactional mail provider is the fallback.
- Cesium and Bentley logos per `brand/README.md`. Copy needs marketing review. Mark the vector card "technology preview".

## Build order

| Step | What | Needs Unreal? |
|---|---|---|
| B1 | Service skeleton from the old leaderboard service: flights API, SQLite, keys, tests, Dockerfile | No |
| B2 | Landing page from the 06C mock, fed by fake flights | No |
| B3 | Consent form, visitor table, email queue, HubSpot CSV or API path, unsubscribe and delete | No |
| B4 | Booth client: capability log, local outbox, upload with retry | Yes (WS15) |
| B5 | Recap screen shows the code, then the QR | Yes |
| B6 | Browser replay (stretch) | No, but needs the track format |

B1 to B3 can start now in parallel with the Unreal work. Test with simulated flights, offline and online, duplicate uploads, and a load run.

## Questions for Jake

1. **Hosting.** Where may this service run (for example Bentley's cloud, a Cesium-owned host, or a small VM)? The old service is a container with a persistent volume.
2. **Domain.** Which hostname, for example a subdomain under cesium.com or bentley.com?
3. **CRM and email.** Is HubSpot the system for this event? (The old email tool writes HubSpot imports.) Who approves the copy and the consent text?
4. **Privacy and security review.** Who signs off on collecting email at the booth and on the hosting? The Bentley information-security team reviews vendors and hosting.
5. **Badge scanner.** Which lead-retrieval product, and can attendee data be exported to us? We only need a post-show join on email.
6. **Retention.** How long may we keep flight and visitor data after the show? Default proposal: 90 days.

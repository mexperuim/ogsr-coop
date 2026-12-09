# Security

OGSR Co-op adds network code to the game engine: every player's game connects to the host (directly
or through Steam) and acts on the messages it receives. A bug there could let another player crash
your game or worse, so security reports are taken seriously.

## Reporting a vulnerability

**Please do not open a public issue.** Use GitHub's private reporting: the repository's **Security**
tab → **Report a vulnerability**. Include the co-op version (`README-COOP.txt`), what an attacker can
do, and how to reproduce it. Please leave real IP addresses, Steam ids and names out of logs.

You will get an answer within a week. Fixes go out as a new release; the report is credited if you
want it to be.

## Supported versions

Only the latest release is supported: every player in a game must run the same version anyway.

## In scope

- anything a remote player or a stranger on the network can do to your game or PC through the co-op
  engine (malformed packets, oversized messages, save or file transfers);
- joining a session without being invited, or session passwords leaking;
- logs exposing personal data.

Bugs in the original game or the upstream OGSR Engine that co-op does not touch belong upstream
(<https://github.com/OGSR/OGSR-Engine>). Cheating inside a co-op game you joined is not a security issue.

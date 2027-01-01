---
title: Servers
description: Join a Minecraft server by address and port directly from the Aoko window.
head:
  - tag: title
    content: Direct Server Joins | Aoko Docs
---

The **Servers** tab joins a server without leaving the game. Enter an address and a port, then click **Join**.

## Use it

- **Address** is the server host, for example `mc.example.net`.
- **Port** defaults to `25565`.
- **Join** asks the game to connect to that server.

## Requirements

- aoko must be connected to the game. Until then, **Join** stays disabled.
- The port must be between 1 and 65535, and the address cannot be empty.

## Limits

- Joining goes through the game's own connect path, so the account menu takes no part in it.
- There is no saved server list.

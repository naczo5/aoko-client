// Servers: join an address.
//
// `server.join` is wired; a saved list is not, so there is no list. The address goes through the
// host's parser: `server_join` validates the string, an unusable one comes back as a refusal the
// banner shows, and the command awaits the bridge's correlated `commandResult`.
//
// That reply is why this row shows a sentence instead of a flag. The bridge refuses a join with an
// `ok: false` result — `in_world`, `no_session`, `helper_not_ready` — and the write itself always
// succeeds, so "sent" was the only thing a fire-and-forget frame could honestly say. Now a refusal
// lands in the refusal slot (`host.error`) with the mapped reason, and this line carries the
// bridge's own success sentence once the join has actually started.

import { useState } from 'react';

import { Card } from '../components/Card';
import { Button, TextInput } from '../components/controls';
import { useHost } from '../host/HostProvider';

export function ServersTab() {
  const host = useHost();
  const [address, setAddress] = useState('');
  const [port, setPort] = useState('25565');
  const [joined, setJoined] = useState<string | null>(null);
  const linked = host.state?.connected === true;
  const parsedPort = Number.parseInt(port, 10);
  const portOk = Number.isInteger(parsedPort) && parsedPort > 0 && parsedPort <= 65535;

  const join = (): void => {
    setJoined(null);
    void host.run(
      () => host.api.serverJoin(address.trim(), parsedPort),
      (message) => setJoined(message),
    );
  };

  return (
    <Card title="Join a server">
      <div className="form-row">
        <TextInput
          label="Server address"
          value={address}
          onChange={setAddress}
          placeholder="mc.example.net"
          mono
        />
        <TextInput label="Port" value={port} onChange={setPort} mono />
        <Button
          variant="primary"
          onClick={join}
          disabled={!linked || !portOk || address.trim() === ''}
          reason={
            !linked
              ? 'Connect to Minecraft first.'
              : 'Enter an address and a port between 1 and 65535.'
          }
        >
          Join
        </Button>
      </div>
      {joined === null ? null : <p className="status-line">{joined}</p>}
    </Card>
  );
}

// Servers: join an address.
//
// `server.join` is wired; a saved list is not, so there is no list. The address goes through the
// host's parser: `server_join` validates the string, and an unusable one comes back as a refusal
// the banner shows.

import { useState } from 'react';

import { Card } from '../components/Card';
import { Button, TextInput } from '../components/controls';
import { useHost } from '../host/HostProvider';

export function ServersTab() {
  const host = useHost();
  const [address, setAddress] = useState('');
  const [port, setPort] = useState('25565');
  const [sent, setSent] = useState(false);
  const linked = host.state?.connected === true;
  const parsedPort = Number.parseInt(port, 10);
  const portOk = Number.isInteger(parsedPort) && parsedPort > 0 && parsedPort <= 65535;

  const join = (): void => {
    setSent(false);
    void host.run(
      () => host.api.serverJoin(address.trim(), parsedPort),
      () => setSent(true),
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
      {sent ? <p className="status-line">Join sent.</p> : null}
    </Card>
  );
}

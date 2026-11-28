// Servers.
//
// `server.join` is wired; the saved list is not, for the same reason the account rows are not.
// The direct-join row is the whole of what this tab can do, and it does it against the host's
// address parser: `server_join` validates the string, and an unusable one comes back as a refusal
// naming the field.

import { useState } from 'react';

import { Card, EmptyState, RefusalNote } from '../components/Card';
import { Button, Chip, TextInput } from '../components/controls';
import { useHost } from '../host/HostProvider';

export function ServersTab() {
  const host = useHost();
  const [address, setAddress] = useState('mc.hypixel.net');
  const [port, setPort] = useState('25565');
  const [last, setLast] = useState<string | null>(null);
  const servers = host.bootstrap?.servers;
  const linked = host.state?.connected === true;
  const parsedPort = Number.parseInt(port, 10);
  const portOk = Number.isInteger(parsedPort) && parsedPort > 0 && parsedPort <= 65535;

  const join = (): void => {
    void host.run(
      () => host.api.serverJoin(address.trim(), parsedPort),
      (requestId) => setLast(`Join sent on the link (request ${requestId}).`),
    );
  };

  return (
    <div className="cards" data-wide="true">
      <Card
        title="Direct connect"
        subject="join"
        caption="Hands the parsed host and port to the bridge, which runs the join in the game."
        actions={
          <Chip tone={linked ? 'ok' : 'warn'}>{linked ? 'link up' : 'no link'}</Chip>
        }
      >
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
                ? 'No bridge link: there is nobody to hand the join request to.'
                : 'A join needs a host and a port between 1 and 65535.'
            }
          >
            Join
          </Button>
        </div>
        <p className="inline-note">
          Server-list ping is not part of this host's surface, so no latency figure is invented
          here. The managed client measured it itself, on its own tick; this host has no command for
          that yet.
        </p>
        {last === null ? null : <p className="inline-note">{last}</p>}
      </Card>

      <Card
        title="Saved servers"
        subject="store"
        actions={<Chip tone="warn">not backed</Chip>}
      >
        <RefusalNote
          title="The saved-server store is not served by this host"
          reason={servers?.reason ?? null}
        />
        <EmptyState
          title="No saved servers to show"
          detail="The list, the add form and delete all write servers.json, so they are refused rather than faked."
        />
      </Card>
    </div>
  );
}

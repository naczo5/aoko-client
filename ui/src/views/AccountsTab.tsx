// Accounts.
//
// The host refuses the row store: the `accounts.json` file layer was deleted with `crates/aoko-app`
// and nothing replaces it. So this tab does what the surface can honestly do — ask the bridge for
// the live session and restore the launcher's one — and renders the refusal for everything that
// needs the file, with the host's own sentence and the command code it came with.
//
// Nothing here works around that: no local storage, no second writer, no greyed-out input that
// silently does nothing.

import { useState } from 'react';

import { Card, EmptyState, RefusalNote } from '../components/Card';
import { Button, Chip } from '../components/controls';
import { useHost } from '../host/HostProvider';

export function AccountsTab() {
  const host = useHost();
  const [last, setLast] = useState<string | null>(null);
  const accounts = host.bootstrap?.accounts;
  const linked = host.state?.connected === true;

  const send = (label: string, call: () => Promise<number>): void => {
    void host.run(call, (requestId) => setLast(`${label}: command #${requestId} queued on the link`));
  };

  return (
    <div className="cards" data-wide="true">
      <Card
        title="Session"
        subject="session"
        caption="The two account commands need nothing but the link, so they are real."
        actions={
          <Chip tone={linked ? 'ok' : 'warn'}>{linked ? 'link up' : 'no link'}</Chip>
        }
      >
        <div className="card__row">
          <Button
            variant="primary"
            disabled={!linked}
            reason="No bridge link: the command has no reader to send it to, and the host refuses rather than queueing it."
            onClick={() => send('Live session', () => host.api.accountGetSession())}
          >
            Ask for the live session
          </Button>
          <Button
            variant="ghost"
            disabled={!linked}
            reason="No bridge link: the command has no reader to send it to, and the host refuses rather than queueing it."
            onClick={() => send('Launcher session', () => host.api.accountRestoreSession())}
          >
            Restore the launcher's session
          </Button>
          {last === null ? null : <span className="card__row-note">{last}</span>}
        </div>
      </Card>

      <Card
        title="Saved accounts"
        subject="store"
        actions={<Chip tone="warn">not backed</Chip>}
      >
        <RefusalNote
          title="The saved-account store is not served by this host"
          reason={accounts?.reason ?? null}
        />
        <EmptyState
          title="No accounts to show"
          detail="A row list, an import and an offline add all write accounts.json, so this build shows none of them rather than a working-looking form that cannot save."
        />
      </Card>
    </div>
  );
}

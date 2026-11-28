// Stats: the counters, the histogram, and one destructive button.
//
// The numbers come from `aoko://state`, which carries the whole `StatsDto` every frame, so the
// panel updates without asking. `stats_reset` is the only mutation, and it returns the zeroed
// counter rather than making this tab guess what "reset" looks like.

import { useState } from 'react';

import { Card, EmptyState } from '../components/Card';
import { Button, Chip } from '../components/controls';
import type { Stats } from '../ipc/contract';
import { useHost } from '../host/HostProvider';

export function StatsTab() {
  const host = useHost();
  const [override, setOverride] = useState<Stats | null>(null);
  const stats = override ?? host.state?.stats ?? host.bootstrap?.stats ?? zero();
  const samples = stats.buckets.reduce((total, bucket) => total + bucket.count, 0);
  const peak = Math.max(1, ...stats.buckets.map((bucket) => bucket.count));

  return (
    <div className="cards" data-wide="true">
      <div className="statgrid">
        <div className="stat">
          <span className="stat__label">Playtime</span>
          <span className="stat__value">{stats.playtime}</span>
          <span className="stat__sub">since the last reset</span>
        </div>
        <div className="stat">
          <span className="stat__label">Clicks</span>
          <span className="stat__value">{stats.totalClicks.toLocaleString()}</span>
          <span className="stat__sub">
            L {stats.leftClicks.toLocaleString()} · R {stats.rightClicks.toLocaleString()}
          </span>
        </div>
        <div className="stat">
          <span className="stat__label">Average CPS</span>
          <span className="stat__value">{stats.averageCps}</span>
          <span className="stat__sub">peak {stats.peakCps}</span>
        </div>
      </div>

      <Card
        title="CPS Distribution"
        subject="samples"
        actions={
          <>
            <Chip mono>{samples} samples</Chip>
            <Button
              variant="ghost"
              onClick={() => {
                void host.run(
                  () => host.api.statsReset(),
                  (fresh) => setOverride(fresh),
                );
              }}
            >
              Reset Stats
            </Button>
          </>
        }
      >
        {stats.buckets.length === 0 ? (
          <EmptyState
            title="No samples yet"
            detail="The histogram fills as clicks land; a fresh counter has nothing to plot."
          />
        ) : (
          <div className="chart" role="img" aria-label={`CPS distribution across ${stats.buckets.length} buckets`}>
            {stats.buckets.map((bucket) => (
              <div key={bucket.label} className="chart__col">
                <div
                  className="chart__bar"
                  style={{ height: `${Math.round((bucket.count / peak) * 100)}%` }}
                  title={`${bucket.count} clicks at ${bucket.label} CPS`}
                />
                <span className="chart__tick">{bucket.label}</span>
              </div>
            ))}
          </div>
        )}
      </Card>
    </div>
  );
}

function zero(): Stats {
  return {
    totalClicks: 0,
    leftClicks: 0,
    rightClicks: 0,
    averageCps: '0.0',
    peakCps: '0.0',
    playtime: '00:00:00',
    buckets: [],
  };
}

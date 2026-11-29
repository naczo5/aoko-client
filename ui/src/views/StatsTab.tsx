// Stats: the counters, the histogram, and one destructive button.
//
// The numbers come from `aoko://state`, which carries the whole `StatsDto` every frame, so the
// panel updates without asking. `stats_reset` is the only mutation, and it returns the zeroed
// counter rather than making this tab guess what "reset" looks like.

import { useState, type CSSProperties } from 'react';

import { Card, EmptyState } from '../components/Card';
import { Button } from '../components/controls';
import type { Stats, StateEvent } from '../ipc/contract';
import { useHost } from '../host/HostProvider';

export function StatsTab() {
  const host = useHost();
  // The reset's own answer, tagged with the state event the panel was showing when the button was
  // pressed. The tag is what ends it: the host has already zeroed its counter when it answers, so
  // the next `aoko://state` tick carries the reset numbers, and an override that outlived the tick
  // pinned the panel to whatever reset returned — every click and every second of playtime after
  // it stayed hidden until the tab was left and reopened.
  const [override, setOverride] = useState<{ stats: Stats; at: StateEvent | null } | null>(null);
  const live = host.state?.stats ?? host.bootstrap?.stats ?? zero();
  const stats = override !== null && override.at === host.state ? override.stats : live;
  const peak = Math.max(1, ...stats.buckets.map((bucket) => bucket.count));

  return (
    <>
      <div className="stats">
        <div className="stat">
          <span className="stat__label">Playtime</span>
          <span className="stat__value">{stats.playtime}</span>
        </div>
        <div className="stat">
          <span className="stat__label">Clicks</span>
          <span className="stat__value">{stats.totalClicks.toLocaleString()}</span>
          <span className="stat__sub">
            {stats.leftClicks.toLocaleString()} left, {stats.rightClicks.toLocaleString()} right
          </span>
        </div>
        <div className="stat">
          <span className="stat__label">Average CPS</span>
          <span className="stat__value">{stats.averageCps}</span>
          <span className="stat__sub">Peak {stats.peakCps}</span>
        </div>
      </div>

      <Card
        title="CPS distribution"
        actions={
          <Button
            variant="ghost"
            onClick={() => {
              void host.run(
                () => host.api.statsReset(),
                (fresh) => setOverride({ stats: fresh, at: host.state }),
              );
            }}
          >
            Reset
          </Button>
        }
      >
        {stats.buckets.length === 0 ? (
          <EmptyState title="No clicks recorded yet." />
        ) : (
          <div className="chart" role="img" aria-label={`CPS distribution across ${stats.buckets.length} buckets`}>
            {stats.buckets.map((bucket, index) => (
              <div
                key={bucket.label}
                className="chart__col"
                style={{ '--stagger': index } as CSSProperties}
              >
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
    </>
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

// Which host answers, decided once at load.
//
// `?mock=<palette>` is the screenshot gate's entry point: it renders the shipped components
// against `host/mock.ts` with no Tauri process. The real window loads `index.html` with no
// query, so the shipped build always takes the live branch.

import { liveHost } from './live';
import { createMockHost } from './mock';
import type { HostApi } from './types';

export type { HostApi, HostMode } from './types';

function requestedMock(): string | null {
  if (typeof window === 'undefined') {
    return null;
  }
  return new URLSearchParams(window.location.search).get('mock');
}

const mockName = requestedMock();

/** The host the window talks to. */
export const host: HostApi = mockName === null ? liveHost : createMockHost(mockName || 'Frost Night');

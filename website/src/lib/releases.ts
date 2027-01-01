import fs from 'node:fs';
import path from 'node:path';
import { createMarkdownProcessor } from '@astrojs/markdown-remark';
import { REPO_SLUG } from './links.mjs';

const RELEASES_URL = `https://api.github.com/repos/${REPO_SLUG}/releases?per_page=100`;
const CACHE_FILE = path.resolve('.releases-cache.json');

export interface Release {
	title: string;
	url: string;
	publishedAt: string | null;
	prerelease: boolean;
	latest: boolean;
	notesHtml: string;
	downloads: number;
}

interface GitHubRelease {
	tag_name: string;
	name: string | null;
	body: string | null;
	html_url: string;
	draft: boolean;
	prerelease: boolean;
	created_at: string;
	published_at: string | null;
	assets?: { name: string; download_count: number }[];
}

function readCache(): GitHubRelease[] | null {
	try {
		const parsed = JSON.parse(fs.readFileSync(CACHE_FILE, 'utf-8'));
		return Array.isArray(parsed) ? parsed : null;
	} catch {
		return null;
	}
}

function writeCache(releases: GitHubRelease[]): void {
	try {
		fs.writeFileSync(CACHE_FILE, JSON.stringify(releases, null, '\t'));
	} catch {
		// A read-only checkout just means the next build refetches.
	}
}

async function fetchFromApi(): Promise<GitHubRelease[] | null> {
	const headers: Record<string, string> = {
		Accept: 'application/vnd.github+json',
		'User-Agent': 'aoko-docs-build',
		'X-GitHub-Api-Version': '2022-11-28',
	};
	const token = process.env.GITHUB_TOKEN;
	if (token) headers.Authorization = `Bearer ${token}`;

	const releases: GitHubRelease[] = [];
	for (let page = 1; ; page++) {
		const response = await fetch(`${RELEASES_URL}&page=${page}`, { headers });
		if (!response.ok) {
			console.warn(`[releases] GitHub API responded ${response.status} ${response.statusText}.`);
			return null;
		}

		const payload: unknown = await response.json();
		if (!Array.isArray(payload)) {
			console.warn('[releases] GitHub API returned an unexpected payload.');
			return null;
		}

		releases.push(...(payload as GitHubRelease[]));
		if (!response.headers.get('link')?.includes('rel="next"')) return releases;
	}
}

const COMPARE_LINK_LINE = /^\s*\*\*Full Changelog\*\*:.*$/i;

// GitHub's generated notes append a "Full Changelog" compare link, sometimes with
// prose after it. The release card links back to GitHub, so drop the line wherever
// it sits and keep the surrounding text. Bodies arrive with CRLF line endings.
function stripCompareLink(body: string): string {
	return body
		.replace(/\r\n?/g, '\n')
		.split('\n')
		.filter((line) => !COMPARE_LINK_LINE.test(line))
		.join('\n')
		.trim();
}

function toTimestamp(release: GitHubRelease): number {
	return Date.parse(release.published_at ?? release.created_at) || 0;
}

let pending: Promise<Release[]> | undefined;

export function getReleases(): Promise<Release[]> {
	pending ??= loadReleases();
	return pending;
}

async function loadReleases(): Promise<Release[]> {
	let payload = await fetchFromApi().catch((error: unknown) => {
		console.warn(`[releases] GitHub API request failed: ${(error as Error).message}`);
		return null;
	});

	if (payload) {
		writeCache(payload);
	} else {
		payload = readCache();
		if (payload) console.warn('[releases] Falling back to the cached release list.');
	}

	if (!payload) {
		console.warn('[releases] No release data available; the changelog will be empty.');
		return [];
	}

	const published = payload
		.filter((release) => !release.draft)
		.sort((a, b) => toTimestamp(b) - toTimestamp(a));

	const markdown = await createMarkdownProcessor({ syntaxHighlight: false });
	const latestTag = published.find((release) => !release.prerelease)?.tag_name;

	const releases: Release[] = [];
	for (const release of published) {
		const notes = stripCompareLink(release.body ?? '');
		releases.push({
			title: release.name?.trim() || release.tag_name,
			url: release.html_url,
			publishedAt: release.published_at,
			prerelease: release.prerelease,
			latest: release.tag_name === latestTag,
			notesHtml: notes ? (await markdown.render(notes)).code : '',
			downloads: (release.assets ?? [])
				.filter((asset) =>
					/^(?:aoko(?:[-_]v[\d.]+)?|aoko-v[\d.]+(?:-beta)?-windows)\.zip$/i.test(asset.name)
					|| /^aoko-v[\d.]+(?:-beta)?-linux\.tar\.gz$/i.test(asset.name),
				)
				.reduce((total, asset) => total + asset.download_count, 0),
		});
	}

	return releases;
}

export function downloadCountLabel(releases: Release[]): string | null {
	const total = releases.reduce((sum, release) => sum + release.downloads, 0);
	if (total === 0) return null;
	if (total < 1000) return String(total);
	return `${Math.floor(total / 100) / 10}k+`;
}

export function formatReleaseDate(iso: string | null): string {
	if (!iso) return 'unreleased';
	const date = new Date(iso);
	if (Number.isNaN(date.getTime())) return 'unreleased';
	return new Intl.DateTimeFormat('en-GB', {
		day: 'numeric',
		month: 'long',
		year: 'numeric',
		timeZone: 'UTC',
	}).format(date);
}

import type { CSSProperties } from 'react';
import type { ProfileDocument } from '../ipc/contract';

/** An illustrative player in range. No game connection or player data is needed. */
export function NametagPreview({ enabled, profile }: { enabled: boolean; profile: ProfileDocument }) {
  const opacity = typeof profile.nametagOpacity === 'number' && Number.isFinite(profile.nametagOpacity)
    ? Math.max(0, Math.min(100, profile.nametagOpacity))
    : 100;
  return (
    <div className="tag-scene" role="img" aria-label="Sample player nametag preview">
      <svg className="tag-scene__land" viewBox="0 0 640 190" preserveAspectRatio="xMidYMax slice" shapeRendering="crispEdges">
        <circle cx="488" cy="93" r="38" fill="var(--text)" />
        <path fill="var(--text)" opacity=".34" d="M0 29h92v-7h29v7h18v6H0zM424 62h32v-6h36v6h31v4h-99z"/>
        <path fill="var(--dim-text)" d="M0 63h72v14h24v10h25v11h37v-5h26v9h42v11h114v-8h35V93h53v9h28v13h62V100h19V86h23V75h80v115H0z"/>
        <path fill="var(--slider-bg)" d="M0 91h71v8h24v10h32v9h33v11h37v10h189v-6h46v-11h44v-8h50V102h56V89h58v101H0z"/>
        <path fill="var(--panel)" d="M0 121h83v9h36v13h72v7h185v-8h41v-7h42v-15h91v-10h90v80H0z"/>
        <g fill="var(--bg)">
          <path d="M0 146h90v8h63v10h103v-6h80v8h154v-8h63v-11h87v43H0z"/>
          <path id="tag-pine" d="M40 166V87h5v79zM38 91h9v9h6v6h-5v4h10v7h-5v4h10v9H22v-9h10v-4h-5v-7h10v-4h-5v-6h6z"/>
          <use href="#tag-pine" x="533" y="-10"/>
          <use href="#tag-pine" transform="translate(463 56) scale(.7)"/>
          <use href="#tag-pine" transform="translate(109 58) scale(.7)"/>
        </g>
      </svg>
      <div className="tag-scene__player">
        {enabled && (
          <span className="tag-scene__label" style={{ '--tag-bg-opacity': `${opacity}%` } as CSSProperties}>
            {profile.nametagShowArmor === true && <span className="tag-scene__armor">◆ 12</span>}
            Mira
            {profile.nametagShowHealth === true && <span className="tag-scene__health">♥ 18</span>}
            {profile.nametagShowHeldItem === true && <span>Apple</span>}
          </span>
        )}
        {(!enabled || profile.nametagHideVanilla !== true) && <span className="tag-scene__vanilla">Mira</span>}
        <svg width="44" height="70" viewBox="0 0 20 32" shapeRendering="crispEdges">
          <path fill="var(--slider-bg)" d="M6 0h8v8H6zM6 19h8v13H6z"/>
          <path fill="var(--text)" d="M7 3h6v4H7zM2 16h4v4H2zm12 0h4v4h-4z"/>
          <path fill="var(--bg)" d="M7 4h2v1H7zm4 0h2v1h-2z"/>
          <path fill="var(--accent)" d="M2 8h16v8h-4v4H6v-4H2z"/>
          <path fill="var(--dim-text)" d="M6 10h1v9H6zm7 0h1v9h-1zm-3 10h4v10h-4z"/>
          <path fill="var(--text)" d="M6 8h8v2H6z"/>
        </svg>
      </div>
    </div>
  );
}

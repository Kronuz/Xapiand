// @ts-check
// Copyright © 2026 Germán Méndez Bravo (Kronuz)
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.

import fs from 'node:fs';
import { defineConfig } from 'astro/config';
import starlight from '@astrojs/starlight';

// The version badge in the header reflects the Xapiand release the docs are built from:
// read PACKAGE_VERSION straight out of the root CMakeLists.txt (skip the ${GIT_VERSION}
// fallback line) so it always matches the tag, with no second place to bump.
const cmake = fs.readFileSync(new URL('../CMakeLists.txt', import.meta.url), 'utf8');
const versionMatch = cmake.match(/set\s*\(\s*PACKAGE_VERSION\s+"([^"$]+)"\s*\)/);
process.env.PUBLIC_XAPIAND_VERSION = versionMatch ? versionMatch[1] : 'dev';

import { kronuzDark, kronuzLight } from '@kronuz/starlight-core/styles/themes.mjs';
import { sidebar } from './src/lib/sidebar.mjs';
import { restLangs } from '@kronuz/starlight-core/plugins/rest-lang.mjs';
import remarkAnsi from '@kronuz/starlight-core/plugins/remark-ansi.mjs';
import remarkHints from '@kronuz/starlight-core/plugins/remark-hints.mjs';
import remarkD2 from '@kronuz/starlight-core/plugins/remark-d2.mjs';
import { pluginRestCurl } from '@kronuz/starlight-core/plugins/ec-rest-curl.mjs';
import { SITE_TITLE, SITE_DESCRIPTION, REPO_URL } from './src/consts';
import rehypeExternalLinks from 'rehype-external-links';

// Xapiand documentation, on Astro + Starlight (Kronuz theme), a migration of the
// former Jekyll site. Search is Starlight's built-in Pagefind (local, static, no
// API key) -- replacing the dead Algolia DocSearch that pointed at kronuz.io.
export default defineConfig({
  site: 'https://kronuz.com',
  base: '/Xapiand',
  // The six Jekyll hint styles (tip/info/caution/warning/unimplemented/construction) are
  // rendered as custom `:::hint{.type}` asides by the shared plugin and CSS.
  markdown: {
    // remarkD2 turns ```d2 fences into themed (light+dark) diagrams at build time
    // by shelling out to the d2 CLI through the shared plugin.
    remarkPlugins: [remarkAnsi, remarkHints, remarkD2],
    // Open external (http/https) links in a new tab; internal links are relative,
    // so they're untouched and keep navigating in place.
    rehypePlugins: [
      [rehypeExternalLinks, { target: '_blank', rel: ['noopener', 'noreferrer'], protocols: ['http', 'https'] }],
    ],
  },
  // The Jekyll site served a /tutorials/ index; keep that URL working
  // (external/bookmarked links) by redirecting to its Astro equivalent.
  redirects: {
    '/tutorials': '/Xapiand/tutorials/home',
  },
  // Let the Vite dev server accept requests coming through a tunnel (ngrok,
  // Cloudflare Tunnel, etc). Vite 7 blocks unknown Host headers by default and
  // replies "Blocked request. This host ... is not allowed"; `allowedHosts: true`
  // turns that check off. Dev-server only -- it has no effect on the build.
  vite: {
    server: {
      allowedHosts: true,
    },
  },
  integrations: [
    starlight({
      title: SITE_TITLE,
      description: SITE_DESCRIPTION,
      logo: { light: './src/assets/logo-light.svg', dark: './src/assets/logo-dark.svg', alt: 'Xapiand' },
      favicon: '/favicon.svg',
      customCss: ['@kronuz/starlight-core/styles/docs.css', '@kronuz/starlight-core/styles/footer.css'],
      // The landing page uses the Jekyll site's typefaces (Lato body, Montserrat
      // display) so it reads like the old home; load them the same way Jekyll did.
      head: [
        // brand/variants/light: .ico for older browsers, touch and app icons.
        { tag: 'link', attrs: { rel: 'icon', href: '/Xapiand/favicon.ico', sizes: '48x48' } },
        { tag: 'link', attrs: { rel: 'apple-touch-icon', href: '/Xapiand/apple-touch-icon.png' } },
        { tag: 'link', attrs: { rel: 'apple-touch-icon', sizes: '152x152', href: '/Xapiand/apple-touch-icon-152.png' } },
        { tag: 'link', attrs: { rel: 'apple-touch-icon', sizes: '167x167', href: '/Xapiand/apple-touch-icon-167.png' } },
        { tag: 'link', attrs: { rel: 'preconnect', href: 'https://fonts.gstatic.com', crossorigin: true } },
        {
          tag: 'link',
          attrs: {
            rel: 'stylesheet',
            href: 'https://fonts.googleapis.com/css2?family=Lato:ital,wght@0,300;0,400;0,700;1,300;1,400;1,700&family=Montserrat:wght@800&display=swap',
          },
        },
      ],
      // "Edit this page" -> GitHub, like the Jekyll "Improve this page" link.
      editLink: {
        baseUrl: `${REPO_URL}/edit/master/site/`,
      },
      expressiveCode: { themes: [kronuzDark, kronuzLight], shiki: { langs: restLangs }, plugins: [pluginRestCurl()] },
      social: [
        { icon: 'github', label: 'GitHub', href: REPO_URL },
      ],
      // The full curated nav, transformed 1:1 from the Jekyll _data/docs.yaml by
      // scripts/gen-sidebar.mjs. Top groups start expanded (collapsed: false).
      sidebar,
      // Relabel the "On this page" #_top entry to the page title (covers both the desktop
      // and mobile TOC); replaces the former TableOfContents/MobileTableOfContents overrides.
      routeMiddleware: './src/starlightRouteData.ts',
      components: {
        // Starlight's head plus the anonymous page-view beacon.
        Head: './src/components/Head.astro',
        // Site title/logo, plus the top-level Docs / Help / About nav (Jekyll header).
        SiteTitle: '@kronuz/starlight-core/components/DocsSiteTitle.astro',
        // Header social bar, plus a version pill (the built release) and a live CI badge,
        // so the page always shows which Xapiand version it documents.
        SocialIcons: '@kronuz/starlight-core/components/DocsSocialIcons.astro',
        // The footer keeps author-only edit links; the title row holds only the title.
        PageTitle: '@kronuz/starlight-core/components/DocsPageTitle.astro',
        EditLink: '@kronuz/starlight-core/components/EditLink.astro',
        Search: '@kronuz/starlight-core/components/Search.astro',
        ThemeSelect: '@kronuz/starlight-core/components/DocsThemeSelect.astro',
        MarkdownContent: '@kronuz/starlight-core/components/DocsMarkdownContent.astro',
        // Server-rendered sidebar: clickable group headers, chevron-only toggle, groups
        // stay expanded when they contain the current page.
        Sidebar: '@kronuz/starlight-core/components/DocsSidebar.astro',
        // Prev/next pager shows each destination's real title, not its "Overview" label.
        Pagination: '@kronuz/starlight-core/components/DocsPagination.astro',
        // Page footer with a site-wide copyright line (like the blog), kept on every page.
        Footer: '@kronuz/starlight-core/components/Footer.astro',
      },
    }),
  ],
});

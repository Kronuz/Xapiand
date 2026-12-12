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
const VERSION = versionMatch ? versionMatch[1] : 'dev';

import { docsMarkdown, kronuzDocs } from '@kronuz/starlight-core/lib/kronuzDocs.mjs';
import { sidebar } from './src/lib/sidebar.mjs';
import { SITE_TITLE, SITE_DESCRIPTION, REPO_URL } from './src/consts';

// Xapiand documentation, on Astro + Starlight (Kronuz theme), a migration of the
// former Jekyll site. Search is Starlight's built-in Pagefind (local, static, no
// API key) -- replacing the dead Algolia DocSearch that pointed at kronuz.io.
export default defineConfig({
  site: 'https://kronuz.com',
  base: '/Xapiand',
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
  // ANSI blocks, hints, D2 diagrams, and external links in a new tab.
  markdown: docsMarkdown,
  integrations: [
    starlight({
      title: SITE_TITLE,
      description: SITE_DESCRIPTION,
      logo: { light: './src/assets/logo-light.svg', dark: './src/assets/logo-dark.svg', alt: 'Xapiand' },
      favicon: '/favicon.svg',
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
      social: [
        { icon: 'github', label: 'GitHub', href: REPO_URL },
      ],
      // The full curated nav, transformed 1:1 from the Jekyll _data/docs.yaml by
      // scripts/gen-sidebar.mjs. Top groups start expanded (collapsed: false).
      sidebar,
      // The docs components, Markdown setup, and route middleware live in
      // @kronuz/starlight-core; the header pill names the release, the badge its CI.
      plugins: kronuzDocs({
        discussions: { backend: 'https://comments.kronuz.com/kronuz' },
        footer: {
          copyright: `© ${new Date().getFullYear()} Germán Méndez Bravo (Kronuz) and © 2015-2020 Dubalu LLC`,
          copyrightHref: '/Xapiand/copyright/',
          copyrightSuffix: '. Released under the MIT License.',
        },
        header: {
          pill: { label: `v${VERSION}`, title: `Xapiand v${VERSION}`, href: `${REPO_URL}/releases/tag/v${VERSION}` },
          badge: { workflow: 'ci.yml', branch: 'master', title: 'CI status' },
        },
      }),
    }),
  ],
});

import { defineConfig } from 'astro/config';
import mdx from '@astrojs/mdx';
import fourd from './src/fourd.mjs';

export default defineConfig({
  site: 'https://miyako.github.io',
  base: '/ReazonSpeech/',
  trailingSlash: 'always',
  integrations: [mdx()],
  markdown: { shikiConfig: { theme: 'material-theme-ocean', langs: [fourd] } },
});

# Publishing

How the page `www.alienmind.eu/loudnalyzer/` comes about. The site is the
sibling repo `../www.alienmind.eu`.

## How it works

- `projects.txt` in the site lists GitHub repo names under `github.com/alienmind`. The name is also
  the page address, so this repo must be called `loudnalyzer`.
- `scripts/fetch-projects.sh` copies `doc/` of each repo: from the sibling folder with the same name
  when there is one, else, and always in CI, from `main` on GitHub.
- `scripts/build-docs.ts` turns `doc/ABOUT.md` into the page. The title comes from `title: "..."` in
  its front matter. Only images directly in `doc/` (and in `doc/gallery/` and `images/`) are
  copied, so the page uses `doc/logo.jpg`, not `doc/design/`.
- The card on the home page is written by hand in `src/App.tsx`.
- The site deploys on a push to its `main` and every night at 03:30 UTC. After the first time, a
  change to `doc/ABOUT.md` on `main` here goes live by itself the next night.

## After the first release

In the site, add `websiteUrl="https://github.com/alienmind/loudnalyzer/releases/latest"` to the card
in `src/App.tsx`. Here, remove "Early version" from `doc/ABOUT.md` once it is true.

Never rename or delete this repo while the site lists it: the site's fetch step fails and nothing
deploys, for any project.

To preview the page with uncommitted changes, this folder has to be called `loudnalyzer` too. The
site then takes it from `../loudnalyzer`: `pnpm fetch:projects`, `pnpm build:docs`, `pnpm dev`.

# Publishing

How the page `www.alienmind.eu/loudnalyzer/` comes about, and what is left to do. The site is the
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

## Steps, in this order

1. Done: the public repo `alienmind/loudnalyzer` with `main` pushed.
2. Only then apply `doc/website.patch` in `../www.alienmind.eu`, commit and push. If the site lists
   a repo that does not exist, its fetch step fails and nothing deploys, for any project.

   ```
   cd ../www.alienmind.eu
   git apply ../normalizer/doc/website.patch
   ```

3. Check `https://www.alienmind.eu/loudnalyzer/index.html` and the card.
4. After the first release, add
   `websiteUrl="https://github.com/alienmind/loudnalyzer/releases/latest"` to the card and remove
   "Early version" from `doc/ABOUT.md`.
5. Delete `doc/website.patch`.

To preview the page with uncommitted changes, this folder has to be called `loudnalyzer` too. The
site then takes it from `../loudnalyzer`: `pnpm fetch:projects`, `pnpm build:docs`, `pnpm dev`.

# Site tools

*For developers who change the look or the publication of <https://iainchesworthlabs.com/aqualink-automate/>.*

How the site is published: [docs/ci-cd.md, "Docs site"](../../docs/ci-cd.md#docs-site-docsyml). How the theme is made: [overrides/README.md](../../overrides/README.md).

| File | Function |
| --- | --- |
| `check_site.py` | Checks the built site: links, anchors, canonical addresses, and no resource from another site. |
| `build_redirects.py` | Writes the redirect pages for the old address on GitHub Pages. It keeps the APT and DNF repositories. |
| `site_paths.json` | The files that can go live between releases. |
| `test_docs_tools.py` | Tests of these files. |

## Build and check

```bash
pip install --require-hashes -r scripts/requirements-docs.txt
zensical build --strict
python3 scripts/zensical-prune-excluded.py
python3 tools/docs/check_site.py site
python3 -m unittest discover -s tools/docs -p 'test_*.py'
```

The product pages (home, Support, Privacy) use the stylesheet `/assets/v1/icl.css` of [icl-site](https://github.com/iainchesworthlabs/icl-site). They have no style with `zensical serve`. To see them correctly, open the preview that the pull request makes. As an alternative, build icl-site and put `site/` in its output as the folder `aqualink-automate`.

## The shared header, footer and palette

`overrides/partials/icl/header.html` and `footer.html` are exact copies from the site kit of icl-site, version **1.3.0**. Do not change them here. When the kit changes, copy the new files and change the version in this paragraph.

`docs/theme.css` has the colours of the product for light and dark. The company site reads the same file for the product's card. After you change a colour, do the contrast check in a checkout of icl-site: `node site/assets/v1/kit/check-palette.mjs <path to docs/theme.css>`.

`docs/icl-app.json` gives the company site the name, the summary and the platforms of the product.

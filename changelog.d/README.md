# Changelog fragments

If a user can see the effect of a pull request, add one file here with the name
`<slug>.<type>.md`. `<type>` is `added`, `changed`, `deprecated`, `removed`, `fixed` or
`security`. The file has one paragraph, which starts with a bold summary and not with a dash:

```markdown
**The heater card shows the set point in the unit that you selected.** Before, it showed Fahrenheit.
```

Do not edit `CHANGELOG.md`. Before a release, `changelog_tool.py assemble` from
`icl-common-infra` moves the fragments into a new section and deletes them (see `docs/releasing.md`).

A pull request that changes only documentation, `.github/`, or `tools/` does not need a fragment. For
other changes that a user cannot see, add the `no-changelog` label to the pull request.

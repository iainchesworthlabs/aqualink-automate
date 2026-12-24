# Changelog fragments

A pull request that changes behaviour a user can see adds one file here, named
`<slug>.<type>.md`. `<type>` is `added`, `changed`, `deprecated`, `removed`, `fixed` or
`security`. The content is one paragraph that starts with a bold summary and has no leading dash:

```markdown
**The heater card shows the set point in the unit you chose.** It showed Fahrenheit before.
```

Do not edit `CHANGELOG.md`. When a release is prepared, `changelog_tool.py assemble` of
`icl-common-infra` moves the fragments into a new section and deletes them (`docs/releasing.md`).

A pull request that changes only documentation, `.github/` or `tools/` needs no fragment. For any
other change that a user cannot see, add the `no-changelog` label to the pull request.

# Lively Realms - rules for coding agents

The full working rules are in [CLAUDE.md](CLAUDE.md): build trees, check layers, directory ownership,
pipeline (own branch -> PR -> self-merge, no force-push, no GitHub Actions), Jira key LR. Read it first.

## graphify (required)

Use graphify for every question about the code, before reading files:

- `graphify query "<question>"`, `graphify path "<A>" "<B>"`, `graphify explain "<concept>"` over graphify-out/.
  They return a scoped subgraph, much smaller than grep output or whole files.
- graphify-out/ is gitignored: in a fresh clone or worktree build the graph first with `graphify update .`
  (AST-only, no API cost). If the command is missing: `pip install --user graphifyy` (the binary is `graphify`).
- After changing code, run `graphify update .` again.
- Don't read code blind with grep when the graph can answer; grep only to find the exact line after the graph
  pointed to the file.

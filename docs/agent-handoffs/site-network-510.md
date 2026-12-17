# Network devlog and roadmap for 5.1.0

Base 8d99dcb7f616373739f165821669d474ecb2c777. Candidate 33712812f79c917b1285cd665b7282fe45a55aa8.
Source for the 14 roadmap updates and traffic figures is 0d4376b617022a317f2cede4efc53238aab6c84f in 5.1.0. Only docs/devlog/systems.json, entries/2026-12-17-network-place.json and regenerated live JSON changed, plus this handoff. The network protocol note links to the versioned guide and both captures. No release status changes.

Reviewed git diff --name-status --no-renames and editorial changes against origin/main. git diff --check and tools/agents/audit_compliance.py --base origin/main passed. tools/site/build.py feed was stable, check found 317 entries and zero errors. tests/site_web_demos.py passed eleven tests including roadmap coverage, one mobile sky test skipped without its external build.
Mac quick NOT RUN under the main documentation and site metadata exception. Next verify Site publication and both localized pages.

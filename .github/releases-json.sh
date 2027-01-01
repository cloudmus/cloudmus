#!/bin/sh
# Prints releases.json: what the app's update check reads (see
# Update::UpdateChecker), in the shape of GitHub's own list of releases, cut
# down to what it reads. Needs gh with a GH_TOKEN, and GITHUB_REPOSITORY.
set -eu
exec gh api "repos/${GITHUB_REPOSITORY}/releases?per_page=30" --jq '[.[] | select(.draft | not)
    | {tag_name, draft, prerelease, published_at, body, html_url,
       assets: [.assets[] | select(.name != "releases.json") | {name, browser_download_url, size}]}]'

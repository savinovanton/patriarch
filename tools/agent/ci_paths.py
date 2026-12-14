"""Conservative routing for preview builds and additional geometry validation."""
import os
import subprocess


def classify(paths):
    groups = set()
    for path in paths:
        if path.startswith(("assets/", "tools/asset_pipeline/")):
            groups.add("geometry")
        elif path == "docs/dev/data-reference.md":
            groups.add("schema")
        elif path.endswith(".md"):
            groups.add("docs")
        elif path.startswith(("data/", "src/content/", "src/loc/", "tools/contentlint/")):
            groups.add("content")
        elif path.startswith(("src/core/", "src/sim/", "bench/")):
            groups.add("simulation")
        elif path.startswith(("src/engine/", "src/ui/", "apps/spike/")):
            groups.add("graphics")
        else:
            groups.add("full")
    return groups or {"full"}


if __name__ == "__main__":
    base = os.getenv("BASE_SHA")
    paths = []
    if base:
        raw = subprocess.check_output(["git", "diff", "--no-renames", "--name-only", "-z", base, "HEAD"])
        paths = os.fsdecode(raw).split("\0")[:-1]
    groups = classify(paths)
    print("Categories:", ", ".join(sorted(groups)))
    with open(os.environ["GITHUB_OUTPUT"], "a") as out:
        print("docs=" + str(groups == {"docs"}).lower(), file=out)
        print("lint=" + str(bool(groups - {"geometry", "graphics", "docs"})).lower(), file=out)
        print("geometry=" + str(bool(groups & {"geometry", "graphics", "full"})).lower(), file=out)

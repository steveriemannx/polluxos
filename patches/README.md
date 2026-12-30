# FreeBSD base patches

Follow the [source and dependency rules](../docs/Build.md). Prepare and commit
the change in a separate FreeBSD checkout at the pinned revision. From that
checkout, export the commit using the next unused four-digit sequence number:

```sh
git format-patch -1 --stdout > /path/to/polluxos/patches/NNNN-description.patch
```

Paths in the patch must be relative to the FreeBSD source root. Review the
series in filename order and test it on a fresh pinned checkout. Do not edit
the `base/freebsd-src` submodule directly.

Reserve top-level `*.patch` files for FreeBSD. Keep [temporary dui patches](dui/README.md)
in their own directory and series.

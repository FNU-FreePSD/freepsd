# Managing packages with fnupkg

Run `fnupkg info NAME` to see the archive size for a repository package or
the installed file size and installation reason for an installed package.
Installing a dependency explicitly marks it as manual. Existing packages
without an automatic marker count as manual.

* `fnupkg autoremove --dry-run` lists unused automatic dependencies in
  removal order. Review the list before running `fnupkg autoremove`.
  Cycles with no removable leaf are kept.
* `fnupkg clean` removes cached regular .fpkg files and reports bytes freed.
  It leaves the repository index and rollback copies in place.
* `fnupkg history` prints recorded operations with UTC timestamps.
* `fnupkg upgrade NAME` saves the current package files and metadata under
  `/var/db/fnupkg/rollback/NAME`. Allow space for a full copy as well as
  the unpacked update. A subsequent upgrade replaces the previous copy.
* `fnupkg rollback NAME` exchanges the installed version with that copy.
  Removing the package also removes its saved copy.

Rollback is per package. It does not undo changes made by scripts or roll
back other packages. Installation is not atomic across power loss.

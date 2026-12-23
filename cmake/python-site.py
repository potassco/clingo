"""
Print the directory where to install platform-specific Python modules.
"""

from argparse import ArgumentParser
from os.path import normpath
from sysconfig import get_config_vars, get_path, get_preferred_scheme


def run():
    """
    Entry point of the script.
    """
    parser = ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--user", action="store_true", help="get user prefix")
    group.add_argument("--prefix", type=str, help="prepend prefix")
    args = parser.parse_args()

    scheme = get_preferred_scheme("user" if args.user else "prefix")
    cvars = get_config_vars()
    if args.prefix is not None:
        prefix = args.prefix
        # Debian's posix_local scheme inserts "local/" to redirect installs
        # from /usr to /usr/local. Python only searches the resulting path for
        # the prefix /usr/local; with other prefixes the scheme only adds a
        # spurious directory level.
        if scheme == "posix_local":
            if normpath(prefix) == "/usr/local":
                prefix = "/usr"
            else:
                scheme = "posix_prefix"
        cvars["base"] = prefix
        cvars["platbase"] = prefix
    print(get_path("platlib", scheme, cvars))


if __name__ == "__main__":
    run()

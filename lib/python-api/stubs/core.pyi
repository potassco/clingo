"""
Core functionality used throughout the clingo package.

Examples
--------

```python
>>> from clingo.core import version
>>> version()
(6, 0, 0)
```
"""

from collections.abc import Callable, Generator, Sequence
from enum import IntEnum
from typing import Any, NamedTuple, Protocol, TypeVar, type_check_only

from typing_extensions import CapsuleType

__all__: list[str] = [
    "Library",
    "Location",
    "Logger",
    "Message",
    "MessageCode",
    "Note",
    "Position",
    "version",
]

def version() -> tuple[int, int, int]:
    """
    Get Clingo's version.

    Returns:
        A tuple (major, minor, revision) representing the Clingo version.
    """

class MessageCode(IntEnum):
    """
    Message categories emitted by the logger.
    """

    AtomUndefined = 4
    """
    An undefined atom in the program.
    """
    Debug = 1
    """
    A debug message.
    """
    Error = 8
    """
    An error message; a corresponding exception is raised later.
    """
    FileIncluded = 5
    """
    The same file included multiple times.
    """
    GlobalVariable = 6
    """
    A global variable in the tuple of an aggregate element.
    """
    Info = 2
    """
    An info message.
    """
    OperationUndefined = 3
    """
    An undefined operation in the program.
    """
    Trace = 0
    """
    A trace message.
    """
    Warn = 7
    """
    A warning message.
    """

class Note(NamedTuple):
    """
    A note attached to a message pointing to related source code.

    Wherever notes are accepted, plain pairs of texts and locations can be
    used, too.
    """

    text: str
    """
    The text of the note.
    """
    location: Location | None = None
    """
    The location of the note.
    """

class Message(NamedTuple):
    """
    A message reported via a logger.

    The texts include neither locations nor message codes. Fields might be
    added in future versions, so access them by name. Since the fields match
    the parameters of `Logger.print` and `Logger.log`, a message can be
    forwarded using `logger.print(*message)`.
    """

    code: MessageCode
    """
    The message code.
    """
    text: str
    """
    The text of the message.
    """
    location: Location | None = None
    """
    The location of the message.
    """
    notes: tuple[Note, ...] = ()
    """
    The notes of the message.
    """

class Logger:
    """
    A logger deciding which messages are reported and passing them on.

    A logger drops messages below its log level and with disabled codes, and
    reports at most `limit` info messages and warnings; trace and debug
    messages do not count. Errors are always reported and do not count either.
    Reported messages are passed as `Message` objects to the output function
    of the logger or, if it has none, printed to stderr in the form
    `<location>: <type>: <text>` followed by one line `<location>: note:
    <text>` per note.

    Loggers can be passed to control objects, rewrite contexts, programs,
    applications, and the parse functions. Passing a logger to several objects
    shares its settings and limit; options like `--info` configure the logger
    of the control object, also if it is shared.

    The output function might be called from other threads, for example, from
    solver threads. Exceptions raised by it are printed as unraisable
    exceptions.

    Examples
    --------

    ```python
    >>> from clingo.core import Library, Logger, MessageCode
    >>> from clingo.control import Control
    >>> messages = []
    >>> logger = Logger(lambda m: messages.append((m.code, m.text, str(m.location))), limit=0)
    >>> ctl = Control(Library(), logger=logger)
    >>> ctl.parse_string("a :- b.")
    >>> ctl.ground()
    <GroundResult.Ok: 0>
    >>> ctl.logger.log(MessageCode.Warn, "a warning")
    >>> for message in messages:
    ...     print(message)
    ...
    (<MessageCode.AtomUndefined: 4>, 'undefined predicate b/0', '<string>:1:6-7')
    (<MessageCode.Warn: 7>, 'a warning', 'None')
    ```
    """

    def __init__(
        self,
        output: Callable[[Message], None] | None = None,
        limit: int = 25,
    ) -> None:
        """
        Create a logger with log level info and no disabled message codes.

        Args:
            output: The function to output reported messages. If omitted,
                messages are printed to stderr.
            limit: The maximum number of info messages and warnings to report
                (0 for no limit).
        """

    def check(self, code: MessageCode) -> bool:
        """
        Decide whether a message with the given code is reported.

        Info messages and warnings count against the limit, so if the function
        returns true, the message has to be passed to `print`.

        Args:
            code: The code of the message.

        Returns:
            Whether to report the message.
        """

    def print(
        self,
        code: MessageCode,
        text: str,
        location: Location | None = None,
        notes: Sequence[Note | tuple[str, Location | None]] = (),
    ) -> None:
        """
        Output a message unconditionally.

        Args:
            code: The code of the message.
            text: The text of the message.
            location: The location of the message.
            notes: The notes of the message.
        """

    def log(
        self,
        code: MessageCode,
        text: str,
        location: Location | None = None,
        notes: Sequence[Note | tuple[str, Location | None]] = (),
    ) -> None:
        """
        Report a message if `check` accepts it.

        Args:
            code: The code of the message.
            text: The text of the message.
            location: The location of the message.
            notes: The notes of the message.
        """

    def enable(self, code: MessageCode, enable: bool = True) -> None:
        """
        Enable or disable messages with the given code.

        Errors cannot be disabled.

        Args:
            code: The code of the messages.
            enable: Whether to enable the messages.
        """

    def enabled(self, code: MessageCode) -> bool:
        """
        Check whether messages with the given code might be reported.

        Unlike `check`, this only takes the log level and the disabled message
        codes into account.

        Args:
            code: The code of the messages.

        Returns:
            Whether the messages are enabled.
        """

    @property
    def limit(self) -> int:
        """
        The maximum number of info messages and warnings to report (0 for no
        limit).

        Setting the limit resets the number of reported messages.
        """

    @limit.setter
    def limit(self, value: int) -> None: ...
    @property
    def level(self) -> MessageCode:
        """
        The log level.

        Messages with codes below the level are dropped; errors are always
        reported. The default level is `MessageCode.Info`.
        """

    @level.setter
    def level(self, value: MessageCode) -> None: ...

class Library:
    """
    A library object that manages Clingo's core resources.

    This object is responsible for storing symbols, strings, and scripts.
    Functions and classes that need to create symbols require an instance of this class.

    This class implements the `ContextManager` interface.
    """

    def __init__(
        self,
        shared: bool = True,
        slotted: bool = True,
        fast_release: bool = False,
    ) -> None:
        """
        Create a library object.

        Args:
            shared: Indicates whether symbols should be created in a thread-safe
                manner. Setting this to false might improve performance in
                single-threaded applications.
            slotted: Use a slotted allocator to store symbols, which usually
                improves performance.
            fast_release: Release stored symbols without checking for references. Leads
                to crashes if symbols are still referenced. Use with care.
        """

    def _capsule(self) -> CapsuleType:
        """
        Get a capsule holding the underlying C library object.
        """

    def collect_symbols(self) -> bool:
        """
        Schedule a garbage collection of the library's symbols.

        The collection runs right away if no thread is using the library's
        symbols and otherwise at the next point where this is safe, like
        between instantiations while grounding. Symbol objects always keep
        their symbols alive.

        Returns:
            Whether the collection ran right away.
        """

    def configure_collection(self, factor: float, minimum: int = 65536) -> None:
        """
        Configure automatic garbage collection of the library's symbols.

        A collection is run once the number of symbols created since the last
        collection (or configuration) reaches the given factor times the
        number of symbols in the library after it, but at least the given
        minimum. This bounds the time
        spent collecting to a constant factor of the time spent creating
        symbols. A factor of zero disables automatic collection, which is the
        default.

        Collections only run at points where they are safe, like between
        instantiations while grounding. Symbol objects always keep their
        symbols alive.

        Args:
            factor: The factor (finite and non-negative).
            minimum: The minimum number of symbols created before a collection.
        """

class Position:
    """
    Represents a position in a source file.

    A `Position` object tracks the location of a symbol or construct
    within a source file, including its file name, line number, and column.
    """

    def __init__(self, lib: Library, file: str, line: int, column: int) -> None:
        """
        Create a position object.

        Args:
            lib: The library object managing symbols.
            file: The file name where the position is located.
            line: The line number in the file.
            column: The column number in the line.
        """

    def __eq__(self, value: object, /) -> bool:
        """
        Compare with another object for equality.

        Args:
            value: The object to compare with.

        Returns:
            Whether the two objects are equal.
        """

    def __ne__(self, value: object, /) -> bool:
        """
        Compare with another object for inequality.

        Args:
            value: The object to compare with.

        Returns:
            Whether the two objects are not equal.
        """

    def __hash__(self) -> int:
        """
        Compute a hash value for this position.

        Returns:
            The hash value.
        """

    def __ge__(self, value: Position, /) -> bool:
        """
        Compare with another position for greater than or equal.

        Args:
            value: The position to compare with.

        Returns:
            Whether this position is greater than or equal to the other one.
        """

    def __gt__(self, value: Position, /) -> bool:
        """
        Compare with another position for greater than.

        Args:
            value: The position to compare with.

        Returns:
            Whether this position is greater than the other one.
        """

    def __le__(self, value: Position, /) -> bool:
        """
        Compare with another position for less than or equal.

        Args:
            value: The position to compare with.

        Returns:
            Whether this position is less than or equal to the other one.
        """

    def __lt__(self, value: Position, /) -> bool:
        """
        Compare with another position for less than.

        Args:
            value: The position to compare with.

        Returns:
            Whether this position is less than the other one.
        """

    @property
    def column(self) -> int:
        """
        The column number.
        """

    @property
    def file(self) -> str:
        """
        The file name.
        """

    @property
    def line(self) -> int:
        """
        The line number.
        """

class Location:
    """
    Represents a range of positions in a source file.

    The `Location` object tracks the start and end positions of a region in the
    file. It is used for error reporting and debugging, providing information about
    the source of the program elements.
    """

    def __init__(self, begin: Position, end: Position) -> None:
        """
        Create a location object.

        Args:
            begin: The beginning of the location.
            end: The end of the location.
        """

    def __eq__(self, value: object, /) -> bool:
        """
        Compare with another object for equality.

        Args:
            value: The object to compare with.

        Returns:
            Whether the two objects are equal.
        """

    def __ne__(self, value: object, /) -> bool:
        """
        Compare with another object for inequality.

        Args:
            value: The object to compare with.

        Returns:
            Whether the two objects are not equal.
        """

    def __hash__(self) -> int:
        """
        Compute a hash value for this location.

        Returns:
            The hash value.
        """

    def __ge__(self, value: Location, /) -> bool:
        """
        Compare with another location for greater than or equal.

        Args:
            value: The location to compare with.

        Returns:
            Whether this location is greater than or equal to the other one.
        """

    def __gt__(self, value: Location, /) -> bool:
        """
        Compare with another location for greater than.

        Args:
            value: The location to compare with.

        Returns:
            Whether this location is greater than the other one.
        """

    def __le__(self, value: Location, /) -> bool:
        """
        Compare with another location for less than or equal.

        Args:
            value: The location to compare with.

        Returns:
            Whether this location is less than or equal to the other one.
        """

    def __lt__(self, value: Location, /) -> bool:
        """
        Compare with another location for less than.

        Args:
            value: The location to compare with.

        Returns:
            Whether this location is less than the other one.
        """

    @property
    def begin(self) -> Position:
        """
        The beginning of the location.
        """

    @property
    def end(self) -> Position:
        """
        The end of the location.
        """

_T = TypeVar("_T")

@type_check_only
class Future(Protocol[_T]):
    """
    The interface of futures created by `EventLoop.create_future`.

    The interface is a subset of `asyncio.Future`.
    """

    def __await__(self) -> Generator[Any, None, _T]: ...
    def add_done_callback(self, fn: Callable[[Any], object], /) -> object: ...
    def cancelled(self) -> bool: ...
    def done(self) -> bool: ...
    def set_exception(self, exception: BaseException, /) -> None: ...
    def set_result(self, result: _T, /) -> None: ...

@type_check_only
class EventLoop(Protocol):
    """
    The interface of event loops passed to the asynchronous functions.

    The interface is a subset of `asyncio.AbstractEventLoop`. It is only used to
    create futures and to notify the loop from background threads, so that
    event loops of other frameworks can be adapted.

    See also: `clingo.control.Control.solve_async`,
    `clingo.control.Control.ground_async`
    """

    def create_future(self) -> Future[Any]: ...
    def call_soon_threadsafe(
        self, callback: Callable[..., object], *args: Any
    ) -> object: ...

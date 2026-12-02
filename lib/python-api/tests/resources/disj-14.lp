% shifting must not separate atoms in a common head cycle
{ c; e }.
a : c | b : e | d.
a :- b.
b :- a.
:- not d, not a.

%% { "options": ["0"]
%% , "solutions": [["a", "b", "c"], ["a", "b", "c", "e"], ["a", "b", "e"], ["c", "d"], ["c", "d", "e"], ["d"], ["d", "e"]] }

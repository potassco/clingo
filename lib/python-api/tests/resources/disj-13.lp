% atoms of disjunctions with false bodies can be derived elsewhere
{ r }.
q(1).
q(1) : r :- s.
s :- not t.
t :- not s.
:- not r.

%% { "options": ["0"]
%% , "solutions": [["r", "s", "q(1)"],
%%                 ["r", "t", "q(1)"]] }

% the false part of nonmonotone #max aggregates can be in a cycle with the
% aggregate: q(2) is only stable if the aggregate holds when no element with
% value 1 is true
d(1..2).
q(Y) : d(Y) :- #max { Y : q(Y); 1 : q(Y) } != 1.
#show q/1.

%% { "options": ["0"]
%% , "solutions": [["q(2)"]] }

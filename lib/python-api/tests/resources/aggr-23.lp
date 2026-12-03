% conditions added later to existing elements of head aggregates
{ r }.
{ q(1) } :- p(1) : r.
1 { p(1); p(1) : q(1) }.

%% { "options": ["0"]
%% , "solutions": [["r", "p(1)"],
%%                 ["r", "p(1)", "q(1)"],
%%                 ["p(1)"],
%%                 ["p(1)", "q(1)"]] }

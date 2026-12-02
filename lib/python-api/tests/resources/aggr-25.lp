% guards of head aggregates do not prune heads that conditions depend on
2 { p(1); p(2) : q }.
q :- p(1).

%% { "options": ["0"]
%% , "solutions": [["p(1)", "p(2)", "q"]] }

% the rule for e/2 is grounded before c(0,0) is derived as a fact, so its
% negative literal adds c(0,*) as unknown and only the final import of the
% projected base defines it
d(0..1).
e(5,5).
c(X,X) :- d(X), e(5,5).
e(X,W) :- d(X), d(W), X < W, not c(X,_).

#show c/2.
#show e/2.

%% { "options": ["0", "--project-anonymous"]
%% , "solutions": [["c(0,0)", "c(1,1)", "e(5,5)"]] }

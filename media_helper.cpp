#include "media_helper.h"
#include <Windows.h>
#include "MinHook.h"
#include <cstdint>
#include <cstring>
#include <cstdio>

typedef int(__thiscall* tBuildLocalizedString)(void* pThis, const char* str, int arg3);
static tBuildLocalizedString oBuildLocalizedString = nullptr;

static const char* kPositiveMediaPrefixes[] = {
    // Good Form Pre-Match ("Attention turns to...")
    "<%team#1-short> have the ability to cause us problems but we're in good form and I think we can win.",
    "<%team#1-short> are a good side but we're in good form and I think we can win.",
    "<%team#1-short> are a good team but we're in good form and I think we can win.",
    // Winning Streak / Opponent Poor Form Pre-Match ("...coming to town")
    "<%team#1-short> shouldn't be underestimated but we're in great form at the moment.",
    "<%team#1-short> shouldn't be underestimated but we're in good form at the moment.",
    "<%team#1-short> are a dangerous side but we're in great form at the moment.",
    "<%team#1-short> are a dangerous side but we're in good form at the moment.",
    // Late-Season / Underdog Poor Form Pre-Match ("Media preview ... match")
    "Our own form hasn't been good but today is the day we turn it round.",
    "We're going to keep searching for a win and today's game will be no different.",
    "We're starting to forget what winning feels like but I think <%team#1-short> may underestimate us.",
    // Exact Pre-Match Bogey Team, Defence Form & Underdog Strings (01235688 - 012359A0)
    "I'm confident we can do what we haven't done ",
    "Our defence is playing incredibly well at the",
    "People will expect us to lose again today but",
    "One player doesn't make a team and I fancy a ",
    // Exact Pre-Match Defensive Record & Unbeaten Run Strings (01234B98 & 01234DF8)
    "Our defensive record is very good but we will",
    "We're unbeaten in <%number#1-text> games and ",
    // Exact Pre-Match Goal Drought Morale Booster (012351C8)
    "We haven't scored for a while but I have fait",
    // Exact Pre-Match Clean Sheet Streak Booster (01235258)
    "We haven't conceded in <%number#1-text> games",
    // Post-Title Underdog / Next Season Outlook ("Will ... defy all odds again")
    "I think the future looks exceedingly bright for the club. We have a great team and I can't wait for next season.",
    "I think we're in a strong position. We've won the title and I hope we can move strongly into next season.",
    // Exact Debut Performance Praise Strings (01220228 - 01220C18)
    "I was pleased with <%person#1-first>{s} debut",
    "I was very pleased with <%person#1-first>{s} ",
    "I was very happy with <%person#1-first>{s} de",
    "It was a good debut performance from <%person",
    "I thought it was an good debut performance an",
    "Let's not take anything away from that perfor",
    "I can't complain about the performance he gav",
    "There are a lot of players who won't enjoy a ",
    "An excellent debut in my opinion and I'd love",
    "It was a marvellous performance from the lad ",
    // Exact Job Security & Poor Form Squad-Defense Strings (012211F0 - 01222338)
    "My position at the club has never been in que",
    "The press are always speculating as to who wi",
    "I understand that the press have to fill thei",
    "I don't agree that my job is on the line. I a",
    "I am not going to waste my time with press sp",
    "The press are too quick to jump on our backs.",
    "It's not panic time. We're not clicking at th",
    "This smacks of overreaction. Our poor run of ",
    "I don't agree. We've got some good players an",
    "Luck hasn't been on our side recently but we ",
    "I think we've just been unlucky. We're bound ",
    "We've just been unlucky. Things will improve ",
    // Exact Star Player Retention Praise Strings (01222D80 - 01222E20)
    "Quality players are always going to be hard t",
    "I'm sure we'd love to see <%person#1-first> s",
    // Exact Injury Cover & Squad Depth Confidence Strings (012232F8 - 01223570)
    "One player doesn't make a team. My squad is c",
    "I think we've got a good enough squad here to",
    "I believe our squad can handle <%person#3-fir",
    "We've got cover for him so it shouldn't be a ",
    "We've got cover for <%person#3-first> so it w",
    "I feel we've got good cover for <%person#3-fi",
    // Exact Player Form & Winning Run Confidence Strings (01224288 - 01225108)
    "<%person#3-first> is really proving himself t",
    "<%person#3-first> has been fantastic for us a",
    "<%person#3-first> has proved he can do very w",
    "As far as I'm concerned <%person#3-first> is ",
    "<%person#3-first> has shown himself to be one",
    "I'm pleased we've had a good run of games but",
    "I have every confidence in my team's ability ",
    "The last <%number#1-text> teams we have playe",
    "We're playing some great football and I'm con",
    // Exact Title Win & Player Form/Debut Defense Strings (0121E038 - 0121EEB8)
    "I agree that this title win has been somethin",
    "It is very rare to win a title with such a yo",
    "I couldn't have asked for much more from them",
    "Who said that? This team are young, talented ",
    "{upper}<%person#1-first> is professional and ",
    "I'm sure <%person#1-first>{s} poor form will ",
    "It was a dismal performance but now he's got ",
    "I don't think the press should be jumping on ",
    // Exact Title Celebration & End-of-Season Effort Strings (0121CF50 - 0121DD68)
    "I think things are looking good. I'm pleased ",
    "I'm very pleased with what we've achieved thi",
    "This is a club which takes some beating and I",
    "I'm already looking forward to next season. W",
    "Winning the title has been a great achievemen",
    "It's a great effort but I don't want them get",
    "It was a great effort from the lads but we sh",
    "My players were excellent this season but the",
    // Exact Title Defense & Champions Praise Strings (0121B9F8 - 0121C9F8)
    "We were always likely to be contenders and I ",
    "Winning the title has done wonders for our co",
    "Winning the title has been a fantastic achiev",
    "It is unusual to win the title with a squad t",
    "I'd like to think you will be able to expect ",
    "It'd be great to defend our title successfull",
    "We would really like nothing better than to d",
    "The squad have been fantastic this season and",
    "I couldn't have asked for more than the title",
    "All credit to the team. I think they've excel",
    // Exact Referee Agreement & Post-Relegation Squad Defense Strings (0121A240 - 0121A678)
    "I think the referee was right. Fair play to h",
    "I think the referee made the correct decision",
    "I think the referee was spot on. I can have n",
    "I don't think we deserved to get relegated. T",
    "I think we were unlucky to get relegated. The",
    "I still can't believe we've been relegated. W",
    // Exact Referee Decision Agreement Strings (01219860 - 01219958)
    "The referee got the decision spot on in my op",
    "I think the officials got the decision right.",
    // Exact .rdata Audit Additions (Referee Agreement, Relegation Defense & Streak Boosters)
    "The referee got the decision spot on in my op",
    "I think the officials got the decision right.",
    "I think the referee was right. Fair play to h",
    "I think the referee made the correct decision",
    "I think the referee was spot on. I can have n",
    "I don't think we deserved to get relegated. T",
    "I think we were unlucky to get relegated. The",
    "I still can't believe we've been relegated. W",
    "We haven't scored for a while but I have fait",
    "We haven't conceded in <%number#1-text> games",
    "Our defensive record is very good but we will",
    "We're unbeaten in <%number#1-text> games and ",
    "I'm confident we can do what we haven't done ",
    "Our defence is playing incredibly well at the",
    "People will expect us to lose again today but",
    "One player doesn't make a team and I fancy a ",
    "I'm pleased we've had a good run of games but",
    "I have every confidence in my team's ability ",
    "The last <%number#1-text> teams we have playe",
    "We're playing some great football and I'm con",

    // 1. Pre-Match & Bookie Oddsg
    "I believe my team has what it takes to beat <%team#1-short>",
    "I think my team has what it takes to beat <%team#1-short>, although it could be tough",
    "I think we're as well prepared as we need to be. I am quietly confident",
    "We definitely have the quality to beat <%team#1-short> but we will still have to be a little bit careful",
    "<%team#1-short> are not as bad as they are being made out, but I'm confident we can beat them",
    "I think this game could be tough but I am confident that we have enough quality to overpower <%team#1-short>",
    "<%team#2-short> are a team that I really expect us to beat.",
    "I can see us beating <%team#2-short> today.",
    "I honestly think we have what it takes to beat <%team#2-short> today.",
    "<%team#2-short> are a good team but if my boys play to their full potential then we can win.",
    "<%team#2-short> are a good side but I think we can win this one today.",
    "<%team#2-short> have the ability to cause us problems but I think we can win if we play to our best.",
    "This is a great club and I'm just praying that the team can get off to a good start",
    "I'm now really starting to feel the pressure, this is a great club and I don't want to let anyone down",
    "This is a massive test for me. I just hope I don't let anyone down",
    "There's bound to be pressure in any game and this one's no different",
    "I am feeling a bit of pressure, it's a great club and I want to do well for them",
    "I just want to get this game over and done with. I'll think about my nerves afterwards",
    "I think that by getting in one or two players we should have a squad capable of avoiding the drop",
    "Changes will have to be made and I intend to bring in players who are capable of saving this club from the drop",
    "I'm intending to make some changes and bring in some players capable of saving this club from relegation",
    "Definitely. I believe we've got the players with the ability to win the division.",
    "Yes, I think the players we've got here are good enough to clinch promotion.",
    "Definitely. We are by far the best team and we have the strongest squad.",
    "We have a chance of winning the title but the players must stay focussed and give their best in every match.",

    // 2. Team Form, Title Wins, Promotion & Relegation
    "We have played some nice football",
    "I can't complain. We've played some",
    "I'm pleased we've been getting the",
    "My players know how I feel about the amount of goals we concede but we have the ability to improve.",
    "I accept that we're conceding too many goals but I have no concerns about my team's commitment.",
    "I think that's slightly unfair. We've played well at times and just not got the lucky breaks.",
    "I think we all know that my destiny is already decided. You know it and I know it.",
    "That's not for me to decide. My job is to manage the team and that's what I'm doing.",
    "That's a question for the powers that be. I'm just concentrating on the job in hand.",
    "I'm here to do a job and I'll carry on unless I'm told otherwise.",
    "There's no manager alive who hasn't endured such speculation at some time. It's part and parcel of the job we do.",
    "I have been feeling the pressure lately but it's nothing I can't handle.",
    "My boys have proved themselves the best in the league and they seem to be getting better with age.",
    "This team may be old but I believe they can win anything. I will not be making changes for the sake of it.",
    "This team has done wonders to win the title and there is no way I will break up this side. Bring on next season!",
    "I'm loving every minute at this club and I want nothing more than to stay and help <%team#1-short> onto greater things.",
    "There's nowhere else in the world I'd rather be right now. I want to stay and lead this club on to better things.",
    "I couldn't dream of leaving this club and promotion has been the icing on the cake. I will certainly be staying.",
    "Managing <%team#1-short> gives me a lot of enjoyment and I want to stay.",
    "I'm enjoying the challenge of managing <%team#1-short> and I want to stay.",
    "Winning promotion has been a great achievement for me and I want to stay.",
    "I am very confident that these players who have won promotion will go on to save us from relegation next season.",
    "These players are fantastic and I firmly believe that they will relish the opportunity to step up a level next season.",
    "I have no doubts in my mind that these players of mine will be able to make the step up.",
    "I love this club and I want nothing more than to stay and help <%team#1-short> get back where they belong.",
    "I'm distraught about relegation but I won't be leaving. I want to stay and get this club back where they belong.",
    "I couldn't dream of leaving this club and I want to get them back where they belong. I will certainly be staying.",
    "Managing <%team#1-short> still gives me a lot of enjoyment and I want to stay.",
    "I'm still enjoying the challenge of managing <%team#1-short> and I want to stay.",
    "Getting relegated has been a blow but I want to stay.",
    "I have no doubts whatsoever that we can bounce straight back up.",
    "I'm fully confident that we can get over this disappointment and bounce straight back up.",
    "These things happen in football. I'm very confident we can bounce straight back up.",
    "I was disappointed to be relegated but I think we have an good chance of reclaiming promotion.",
    "I was disappointed to be relegated but we have an good chance of bouncing straight back.",
    "I don't think we deserved to get relegated and we have a good chance of coming straight back up.",

    // 3. Individual Players, Injuries, Debuts & Transfers
    "<%person#3-first> has been superb",
    "Any team wanting <%person#3-first>",
    "<%person#3-first> is an <%team#1-short>",
    "<%person#1-first> is a quality player and there's no way I would think about dropping him.",
    "He's the first name on the team-sheet as far as I'm concerned. I will certainly not be dropping him.",
    "I don't think <%person#1-first> has been playing badly at all. I'm certainly not going to drop him.",
    "<%person#1-first> is an essential part of my team and I will give him as much time as he needs to turn his game around.",
    "I have full confidence in <%person#1-first>{s} ability to improve his form and I will give him the opportunity to do so.",
    "I don't think it's fair to focus your criticism on <%person#3>. I have full faith in <%person#1-first>{s} ability to play himself into form.",
    "I'm not sure a player of his ability is replaceable",
    "Most teams would miss a player of his quality",
    "<%person#3-first>{s} a big player for us, we'll definitely miss him",
    "<%person#3-first> is a good player but so are some of my squad players",
    "He'll be missed but hopefully we'll get by without him",
    "We'll miss him but I feel we've got adequate cover",
    "I have no doubt that <%person#6-surname> can come in and do well",
    "I am very confident that <%person#6-surname> can step in for <%person#3-surname>",
    "I will have no hesitation in putting <%person#6-first> in for <%person#3-surname>",
    "It's a blow to lose <%person#3-first> but I feel <%person#6-first> can step up",
    "<%person#3-first>{s} an important part of this team but I feel <%person#6-first> will provide adequate cover",
    "We'll miss <%person#3-first> but I feel <%person#6-first> has what it takes",
    "<%person#3-first> is a vital part of our team and we'll certainly feel his absence",
    "<%person#3-first> can't be replaced - he's a big loss",
    "<%person#3-first>{s} a big player for us - we'll definitely miss him",
    "It's a blow to lose <%person#3-first> but I feel we've got adequate cover for him",
    "<%person#3-first>{s} an important part of this team but I feel we've got adequate cover",
    "We'll miss <%person#3-first> but I feel we've got adequate cover",
    "<%person#3-first> is {an}<%team#1-short> player and I'm confident he'll be staying",
    "I'm confident <%person#3-first> will stay with us",
    "<%person#3-first> is not going anywhere. He will stay at <%team#1-short>",
    "<%person#3-first> has a contract with us and I hope he will honour that",
    "I want <%person#3-first> to stay and I hope he feels the same",
    "I don't want <%person#3-first> to go anywhere. I really hope he will stay at <%team#1-short>",
    "I am very pleased to have <%person#1-first> in my team and he will undoubtedly play a major role for us",
    "<%person#1-first> is a quality player and he is bound to have a massive impact on my current squad",
    "I fully expect <%person#1-first> to have a massive impact on the club",
    "<%person#1-first> is a fine player and he will definitely bring more quality to the side",
    "I'm sure <%person#1-first> can do well for us",
    "I think <%person#1-first> is a quality player and I'm sure he will do well for us",
    "I am very pleased to have signed <%person#1-first> and I think he will make a big impact for us when he eventually makes the first-team",
    "<%person#1-first> has great potential and he is bound to have a massive impact in a few years",
    "I think <%person#1-first> can go on to become a key player for us over the next five years",
    "<%person#1-first> is a promising player but he still has a lot to learn before he's ready for first-team action",
    "<%person#1-first> is not ready for first-team action yet but he certainly has the potential if he works hard",
    "<%person#1-first> is a long way from the finished article but with hard work he can make it to the top",
    "I couldn't have asked any more from the lad. I'm delighted he has signed for <%team#1-short> and I'm sure <%person#1-first> will be a big hit with the fans.",
    "What a performance! <%person#1-first> will be a great signing for this club and I'm delighted to have captured his signature.",
    "I'm delighted for the lad. Signing <%person#1-first> was a great moment for <%team#1-short> and I think we'll see more of these sort of performances from him.",
    "I don't think too many people would complain about that performance. <%person#1-first> has what it takes to do well at this club and I hope he can take this form and build on it.",
    "I thought it was an excellent debut performance. I brought <%person#1-first> here to do a job and he's shown that he's ready to repay me.",
    "It was an outstanding debut performance from <%person#1-first> and I hope he'll be able to build on this performance.",
    "It was a good performance from <%person#1-first> and I'm delighted to have captured his signature.",
    "I'm very pleased with him. I believe <%person#1-first> will prove to be an excellent signing for this club and there will be lots more to come from him.",
    "I thought it was a good debut performance and I'm very pleased. I brought <%person#1-first> here to do a job and he's shown that he's ready to repay me.",
    "It was a good debut performance from <%person#1-first> and I hope he'll be able to build on this performance.",
    "I think it was great to finally see him making his <%team#1-short> debut. I have no doubt that <%person#1-first> will become an excellent signing for us.",
    "It was great to finally see <%person#1-first> in {an}<%team#1-short> shirt and I have no doubt he will be an excellent signing for us.",
    "I was very happy to see <%person#1-first> get through his first game and I firmly believe he will be a great signing for <%team#1-short>.",
    "I thought <%person#1-first> did very well considering it was his first game for us. I firmly believe that you will see the best of him as he gets used to the way we play.",
    "I signed <%person#1-first> because I believe he'll be a very good player for this club and I think his game will go from strength to strength as he gets used to our system.",
    "I was happy with <%person#1-first>{s} performance and I think he can do well for <%team#1-short> once he gets used to the way we play.",
    "I signed <%person#1-first> because I think he's a fantastic player and I haven't seen anything that changes my view.",
    "I'm sure you don't expect me to pay any attention to debuts. {upper}<%person#1-first> has joined this club because I think he will be a great signing for us.",
    "I'm not interested in talking about debut performances. I signed <%person#1-first> because he's a great player.",
    "One performance doesn't change a player's ability. I think it was great to see <%person#1-first> finally making his <%team#1-short> debut and I have no doubt that he will become an excellent signing for us.",
    "I don't think the press should pay much attention to one performance. I felt it was great to finally see <%person#1-first> in {an}<%team#1-short> shirt and I have no doubt he will be an excellent signing for us.",
    "It wasn't the best of starts but plenty of players have poor debuts and I firmly believe <%person#1-first> will be a great signing for <%team#1-short>.",
    "<%person#3-first> would be a great signing and I hope to make him {an}<%team#1-short> player as soon as possible.",
    "I think <%person#3> would definitely be a great addition to our <%team#1-short> squad.",
    "I'm a big fan of <%person#3> and I'd love to make him {an}<%team#1-short> player.",
    "<%person#3-first> is just one of a number of players I'm looking at.",
    "Definitely. <%person#3-surname> is an excellent player and I'll be telling my players to mark him tightly.",
    "I'm a big fan of <%person#3-surname> but I hope he doesn't have a good game!",
    "<%person#3-surname> will be as solid as ever but I think our attackers have the ability to cause him a few problems.",
    "I think <%person#3-surname> has done ok recently. It's nothing to worry about.",
    "I'm positive an improvement from <%person#3-surname> will be just around the corner.",

    // 4. National Team Manager Questions
    "It would be difficult to include <%person#3-surname> in future squads if he does not apologise.",
    "I have no comment on this subject. My only concern is preparing the squad for the upcoming game.",
    "I understand their concerns and will work harder to keep good relations between myself and club managers.",
    "I feel international friendlies play an important part in preparation for competitive games.",

    // 5. Post-Match Referee Decisions (Safe / Positive Rapport, No FA Ban)
    "These things happen in football. Referees do a difficult job.",
    "I'm obviously disappointed but I can take it on the chin.",
    "I'm not happy but I can accept the decision.",
    "Unfortunately these things happen in football.",
    "I have sympathy for <%team#1-short> but that's football sometimes.",
    "I feel sorry for <%team#1-short> but these things happen.",

    // 6. Player Draws the Plaudits / Good Form Praise
    "<%person#1-first> is the first name on the team-sheet as far as I'm concerned.",
    "I think there's more to come from <%person#1-first> and I will look to get that out of him.",
    "<%person#1-first> is enjoying his football and I hope it continues.",
    "He is playing well at the moment and deserves all the praise he is getting.",
    "<%person#1-first> has been in great form recently and I'm delighted with him.",
    "I'm delighted with <%person#1-first>{s} form and hope he can keep it up.",

    // 7. Youth Prospects, Breakthroughs & New Contracts
    "He is a great prospect and I expect him to have a big future at this club.",
    "<%person#1-first> has a bright future ahead of him if he continues to work hard.",
    "I'm delighted <%person#1-first> has signed a new deal. He is a key part of our future.",
    "We are always looking to tie our best players down to long-term contracts.",
    "<%person#1-first> deserves his new contract after the way he has performed.",

    // 8. Cup Draws, Giant-Killing & Underdog Matches
    "It's a tough draw against <%team#1-short> but we'll give it our best shot.",
    "We're looking forward to testing ourselves against <%team#1-short>.",
    "Cup football is all about upsets and we believe we can cause one.",
    "We won't be taking <%team#1-short> lightly. We'll prepare as we do for any game.",
    "<%team#1-short> deserve respect and we'll have to be at our best to beat them.",

    // 9. Opposing Manager Praise / Mind Games (Respectful / Positive Rapport)
    "I have a lot of respect for <%person#1> and the job he has done at <%team#1-short>.",
    "<%person#1> is a fine manager and it's always a tough test against his teams.",
    "I get on well with <%person#1> and I'm looking forward to the match.",
    "<%person#1> has built a strong side at <%team#1-short>.",

    // 10. Player Unhappiness / Transfer Speculation / Squad Harmony
    "<%person#1-first> is happy here and remains fully committed to <%team#1-short>.",
    "There is no problem between myself and <%person#1-first>.",
    "I'm confident we can resolve any issues and keep <%person#1-first> at the club.",
    "The dressing room spirit here is fantastic and everyone is pulling in the same direction.",
    "We have a great bunch of lads here and team spirit has never been better.",

    // 11. Returning From Long-Term Injury
    "It's great to have <%person#1-first> back in contention after so long out.",
    "<%person#1-first> has worked really hard on his fitness and it's a boost to have him back.",
    "Having <%person#1-first> fit again is like signing a new player for us.",

        // 12. Good Form / Unbeaten Run Pre-Match ("Attention turns to...")
    "<%team#1-short> have the ability to cause us problems but we're in good form and I think we can win.",
    "<%team#1-short> are a good side but we're in good form and I think we can win.",
    "<%team#1-short> are a good team but we're in good form and I think we can win.",
    "We're in good form at the moment and I'm confident we can get a result against <%team#1-short>.",
    "The lads are full of confidence right now and I think we can beat <%team#1-short>.",
    "We've been playing well recently and I believe we have enough to beat <%team#1-short>.",

    // 13. Poor Form / Losing Streak / Turning Things Around (Morale-Preserving)
    "Things haven't gone our way recently but the players are working hard to turn it around.",
    "We've had a tough run of results but I have full faith in my squad to bounce back.",
    "The spirit in the camp is still good and I'm confident a win is just around the corner.",
    "We just need one good result to kickstart our season and get our confidence back.",
    "I can't fault the effort of my players and I'm sure our luck will change soon.",
    "We're going through a sticky patch at the moment but we'll come through it stronger.",

    // 14. Derbies & Fierce Rivalry Matches
    "Form goes out of the window in a derby match and we'll be giving everything to win it for the fans.",
    "We know how much this game means to the supporters and the players are fired up for it.",
    "Local derbies are always special occasions and I'm confident we can come out on top.",
    "It's going to be a passionate atmosphere and we're ready for the battle against <%team#1-short>.",

    // 15. Loan Players (Your Players Out on Loan & Players Loaned to You)
    "<%person#1-first> is doing very well out on loan and gaining valuable first-team experience.",
    "I'm pleased with the progress <%person#1-first> has made during his loan spell.",
    "<%person#1-first> has been a great addition to our squad since arriving on loan.",
    "We're delighted to have <%person#1-first> on loan and he's shown what a quality player he is.",
    "I'd love to keep <%person#1-first> here permanently if we can agree a deal.",

    // 16. International Call-Ups & Club-vs-Country
    "It's a great honour for <%person#1-first> to be called up by his country and we're proud of him.",
    "<%person#1-first> deserves his international call-up after his recent performances for us.",
    "Playing international football will only help <%person#1-first> develop further as a player.",

    // 17. Captaincy, Key Leaders & Senior Pros
    "<%person#1-first> is a fantastic leader both on and off the pitch.",
    "<%person#1-first> sets a great example for the younger players at the club.",
    "<%person#1-first> is a model professional and a vital member of our squad.",
    "Having someone of <%person#1-first>{s} experience in the dressing room is invaluable.",

    // 18. Transfer Deadline / Squad Depth / Transfer Rumor Deflections
    "I'm very happy with the squad I have assembled here and I don't feel we need to make any changes.",
    "We're always on the lookout for quality players who can improve the squad.",
    "<%person#1-first> is a top player and it's natural that other clubs are admiring him, but he's staying here.",
    "There is no truth in the rumours linking <%person#1-first> with a move away from <%team#1-short>.",
    "I'm delighted with the business we've done in the transfer market.",

    // 19. Post-Match Win / Draw / Narrow Defeat Reactions
    "I'm delighted with the three points and the way the lads applied themselves today.",
    "That was a fantastic team performance and we fully deserved the victory.",
    "It was a hard-fought point and I'm pleased with the character my players showed.",
    "We didn't get the rub of the green today, but I can't fault the effort from my players.",
    "We played well enough to get something out of the game and we'll take the positives into the next match.",

    // 20. Late-Season Title / Promotion Run-In
    "Every game is like a cup final at this stage of the season and we're ready for it.",
    "We've worked hard all season to get into this position and we're determined to finish the job.",
    "The players know what is at stake today and I'm confident they will rise to the occasion.",
    "There's still a lot of football to be played but we're in a great position and full of belief.",

    // 21. Late-Season Relegation Battle / Survival Fight
    "We know we're in a battle at the bottom but the players have the character to get us out of it.",
    "This is a massive game for us and we'll be fighting for every single ball against <%team#1-short>.",
    "We're not giving up without a fight and I believe we can get the result we need today.",
    "If we show the same spirit we've shown in training this week, we can beat <%team#1-short>.",

    // 22. Top-of-the-Table Clash ("Six-Pointer")
    "Games against <%team#1-short> are always tight but we're confident we can come out on top.",
    "Both teams are in great form so it should be a fantastic game, and I think we can win it.",
    "Beating <%team#1-short> today would be a massive boost for us and we're going all out for the three points.",

    // 23. Heavy Underdog / Tough Away Fixture
    "<%team#1-short> are favourites for a reason but we're going there to give them a real game.",
    "Nobody expects us to get anything today, which takes the pressure off my players.",
    "We respect <%team#1-short> but we won't be going there just to make up the numbers.",
    // 24. Post-Title Underdog / Next Season Outlook ("Will ... defy all odds again")
    "I think the future looks exceedingly bright for the club. We have a great team and I can't wait for next season.",
    "I think we're in a strong position. We've won the title and I hope we can move strongly into next season.",

    // 25. End-of-Season Achievement & Fan/Board Celebration
    "The players have been magnificent all season and deserve every bit of success they've had.",
    "This is a fantastic moment for everyone connected with <%team#1-short>, especially the supporters.",
    "I'm immensely proud of my players for what they have achieved this season.",
    "We've worked tirelessly all year for this and it's a great reward for the whole squad.",

    // 26. Manager of the Month / Manager of the Year Award Reaction
    "It's always nice to receive individual recognition, but this award is really for the players and my staff.",
    "I'm delighted to win the award, though the credit has to go to the players for their performances on the pitch.",
    "This is a reflection of how well the whole team has been playing recently.",

    // 27. Summer Transfer Window / High-Profile Signing Reaction
    "I'm thrilled to have brought <%person#1-first> to <%team#1-short> and I know the fans will love watching him.",
    "<%person#1-first> is the exact type of player we've been looking for to strengthen our squad.",
    "Signing a player of <%person#1-first>{s} calibre shows the ambition we have at this club.",
    "I'm confident <%person#1-first> will settle in quickly and become a key player for us.",

    // 28. New Stadium / Training & Youth Facility Upgrades
    "This is massive news for the club and shows the ambition the board has to take <%team#1-short> forward.",
    "Having state-of-the-art facilities will be a huge boost for both our current squad and future youth prospects.",
    "The fans deserve a stadium like this and it's an exciting time to be part of <%team#1-short>.",

    // 29. Board Takeover / New Chairman Reaction
    "My focus remains purely on preparing the team and getting results on the pitch.",
    "I'm looking forward to sitting down with the new board and discussing our plans to move the club forward.",
    "Whoever is in charge, my commitment to <%team#1-short> and these players remains 100%.",

    // 30. Continental Qualification & European Draws
    "Qualifying for European football is a fantastic achievement for everyone at <%team#1-short>.",
    "Testing ourselves against the best teams in Europe is what every player and manager dreams of.",
    "It's a tough group but we're here on merit and we'll give a good account of ourselves.",

    // 31. Veteran Retirement / Club Legend Tribute
    "<%person#1-first> has been a fantastic servant to this club and thoroughly deserves all the praise.",
    "Players like <%person#1-first> are rare in modern football and he will be missed in the dressing room.",
    "It's been a privilege to work with <%person#1-first> and I wish him all the best for the future."
};

static bool PrefixMatchesWithWildcard(const char* str, const char* prefix) {
    while (*prefix) {
        if (std::strncmp(prefix, "<%person#", 9) == 0 && prefix[9] >= '1' && prefix[9] <= '9') {
            if (std::strncmp(str, "<%person#", 9) != 0 || str[9] < '1' || str[9] > '9') {
                return false;
            }
            prefix += 10;
            str += 10;
            continue;
        }
        if (std::strncmp(prefix, "<%team#", 7) == 0 && prefix[7] >= '1' && prefix[7] <= '9') {
            if (std::strncmp(str, "<%team#", 7) == 0 && str[7] >= '1' && str[7] <= '9') {
                prefix += 8;
                str += 8;
                continue;
            }
            if (std::strncmp(str, "<%club#", 7) == 0 && str[7] >= '1' && str[7] <= '9') {
                prefix += 8;
                str += 8;
                continue;
            }
            return false;
        }
        if (*str != *prefix) {
            return false;
        }
        ++str;
        ++prefix;
    }
    return true;
}

static bool IsPositiveMediaChoice(const char* str) {
    uintptr_t addr = reinterpret_cast<uintptr_t>(str);
    if (addr < 0x01000000 || addr > 0x01400000) {
        return false;
    }
    if (std::strncmp(str, "{upper}", 7) == 0) {
        str += 7;
    }
    for (const char* prefix : kPositiveMediaPrefixes) {
        if (PrefixMatchesWithWildcard(str, prefix)) {
            return true;
        }
    }
    return false;
}

typedef void* (__thiscall* tStringInsert)(void* pInnerStr, int index, const char* prefix, int count);
static const tStringInsert fnStringInsert = reinterpret_cast<tStringInsert>(0x00DD3DE0);

static int __fastcall hkBuildLocalizedString(void* pThis, void* /*edx*/, const char* str, int arg3) {
    bool isPos = (str && IsPositiveMediaChoice(str));
    int ret = oBuildLocalizedString(pThis, str, arg3);
    if (isPos && pThis) {
        void** ppInner = reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(pThis) + 8);
        if (*ppInner) {
            void* newBuf = fnStringInsert(*ppInner, 0, "[+] ", 4);
            if (newBuf) {
                *ppInner = newBuf;
            }
        }
    }
    return ret;
}

typedef void* (__cdecl* tGetHumanManager)(uint8_t flag);
typedef int16_t(__thiscall* tGetNewsCount)(void* pInbox);
typedef void* (__thiscall* tGetNewsItem)(void* pInbox, int index);

static tGetHumanManager oGetHumanManager = nullptr;
static const tGetNewsCount fnGetNewsCount = reinterpret_cast<tGetNewsCount>(0x00727100);
static const tGetNewsItem fnGetNewsItem = reinterpret_cast<tGetNewsItem>(0x00727110);

static bool g_ForcedMustRespond = false;

static void ScanAndLockMustRespond(void* pHumanMgr) {
    __try {
        bool hasUnansweredMedia = false;
        int16_t count = fnGetNewsCount(pHumanMgr);
        int start = (count > 150) ? (count - 150) : 0;
        for (int i = start; i < count; ++i) {
            void* pNews = fnGetNewsItem(pHumanMgr, i);
            if (!pNews) continue;
            uintptr_t vtable = *reinterpret_cast<uintptr_t*>(pNews);
            if (vtable == 0x010A4554 || vtable == 0x012E7B4C || vtable == 0x010A45C4) {
                uintptr_t compOrFlag = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uintptr_t>(pNews) + 0x94);
                bool hasCorruptCompPtr = (compOrFlag != 0 && compOrFlag < 0x10000);

                int16_t* pState = reinterpret_cast<int16_t*>(reinterpret_cast<uintptr_t>(pNews) + 0x20);
                if (!hasCorruptCompPtr && (*pState == -3 || *pState == -4)) {
                    *pState = -2;
                }
                if (!hasCorruptCompPtr && *pState == -2) {
                    hasUnansweredMedia = true;
                }
            }
        }

        uint8_t* pMustRespondLock = reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(pHumanMgr) + 0x10);
        if (hasUnansweredMedia) {
            if (*pMustRespondLock == 0) {
                *pMustRespondLock = 1;
                g_ForcedMustRespond = true;
            }
        } else if (g_ForcedMustRespond) {
            *pMustRespondLock = 0;
            g_ForcedMustRespond = false;
        }
    } __except (1) {
    }
}

static void* __cdecl hkGetHumanManager(uint8_t flag) {
    void* pHumanMgr = oGetHumanManager(flag);
    if (flag == 1 && pHumanMgr) {
        ScanAndLockMustRespond(pHumanMgr);
    }
    return pHumanMgr;
}

static bool IsValidCompObject(uintptr_t ptr) {
    if (ptr < 0x10000 || (ptr & 0x3) != 0) {
        return false;
    }
    __try {
        uintptr_t vtable = *reinterpret_cast<uintptr_t*>(ptr);
        if (vtable < 0x01000000 || vtable > 0x01400000 || (vtable & 0x3) != 0) {
            return false;
        }
        uintptr_t fnGetId = *reinterpret_cast<uintptr_t*>(vtable + 0x10);
        return (fnGetId >= 0x00401000 && fnGetId < 0x01000000);
    } __except (1) {
        return false;
    }
}

static void ScanAndLockMustRespond(void* pHumanMgr) {
    __try {
        bool hasUnansweredMedia = false;
        int16_t count = fnGetNewsCount(pHumanMgr);
        int start = (count > 150) ? (count - 150) : 0;
        for (int i = start; i < count; ++i) {
            void* pNews = fnGetNewsItem(pHumanMgr, i);
            if (!pNews) continue;
            uintptr_t vtable = *reinterpret_cast<uintptr_t*>(pNews);
            if (vtable == 0x010A4554 || vtable == 0x012E7B4C || vtable == 0x010A45C4) {
                uintptr_t compOrFlag = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uintptr_t>(pNews) + 0x94);
                bool hasCorruptCompPtr = (compOrFlag != 0 && !IsValidCompObject(compOrFlag));

                int16_t* pState = reinterpret_cast<int16_t*>(reinterpret_cast<uintptr_t>(pNews) + 0x20);
                if (!hasCorruptCompPtr && (*pState == -3 || *pState == -4)) {
                    *pState = -2;
                }
                if (!hasCorruptCompPtr && *pState == -2) {
                    hasUnansweredMedia = true;
                }
            }
        }

        uint8_t* pMustRespondLock = reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(pHumanMgr) + 0x10);
        if (hasUnansweredMedia) {
            if (*pMustRespondLock == 0) {
                *pMustRespondLock = 1;
                g_ForcedMustRespond = true;
            }
        } else if (g_ForcedMustRespond) {
            *pMustRespondLock = 0;
            g_ForcedMustRespond = false;
        }
    } __except (1) {
    }
}

static void* __cdecl hkGetHumanManager(uint8_t flag) {
    void* pHumanMgr = oGetHumanManager(flag);
    if (flag == 1 && pHumanMgr) {
        ScanAndLockMustRespond(pHumanMgr);
    }
    return pHumanMgr;
}

typedef uint32_t(__fastcall* tBuildMediaNewsPacket)(uintptr_t pNews, uintptr_t edx);
static tBuildMediaNewsPacket oBuildMediaNewsPacket = nullptr;

static uint32_t __fastcall hkBuildMediaNewsPacket(uintptr_t pNews, uintptr_t edx) {
    if (pNews > 0x10000) {
        uintptr_t* pComp = reinterpret_cast<uintptr_t*>(pNews + 0x94);
        if (*pComp != 0 && !IsValidCompObject(*pComp)) {
            *pComp = 0; // Safe fallback: FUN_008d09b0 sets uVar1 = 0xffffffff when +0x94 == 0
        }
    }
    return oBuildMediaNewsPacket(pNews, edx);
}

void InitMediaHelperHooks() {
    if (MH_CreateHook((LPVOID)0x00DD5BB0, &hkBuildLocalizedString, (LPVOID*)&oBuildLocalizedString) == MH_OK) {
        MH_EnableHook((LPVOID)0x00DD5BB0);
    }
    if (MH_CreateHook((LPVOID)0x004EF160, &hkGetHumanManager, (LPVOID*)&oGetHumanManager) == MH_OK) {
        MH_EnableHook((LPVOID)0x004EF160);
    }
    if (MH_CreateHook((LPVOID)0x008D09B0, &hkBuildMediaNewsPacket, (LPVOID*)&oBuildMediaNewsPacket) == MH_OK) {
        MH_EnableHook((LPVOID)0x008D09B0);
    }
}



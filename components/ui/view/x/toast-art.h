/**
 * @file toast-art.h
 * @brief Supply reusable vector marks for transient status messages.
 */

#ifndef XOS_UI_VIEW_X_TOAST_ART_H
#define XOS_UI_VIEW_X_TOAST_ART_H

namespace XOS::UI::Detail {

inline constexpr const char* kToastArtwork[] = {
    R"svg(<svg width="46" height="46" viewBox="0 0 46 46" xmlns="http://www.w3.org/2000/svg">
<defs>
<linearGradient id="sky" x1=".3" y1="0" x2=".57" y2=".95"><stop stop-color="#4264D2"/><stop offset=".34" stop-color="#92B9FF"/><stop offset=".64" stop-color="#FFE2BC"/><stop offset=".8" stop-color="#FF9D60"/><stop offset="1" stop-color="#F5574F"/></linearGradient>
<linearGradient id="sea" x2=".15" y2="1"><stop stop-color="#A3D2FF"/><stop offset="1" stop-color="#1870D6"/></linearGradient>
<clipPath id="a"><rect x="1" y="1" width="40" height="40" rx="10"/></clipPath></defs>
<g clip-path="url(#a)">
<path fill="url(#sky)" d="M0 0H42V40H0Z"/>
<circle fill="#FFF6CF" cx="27.5" cy="18" r="4"/>
<path fill="#897BB5" d="M0 23l8-5 4 1 6-5 8 8 9-4 8 6v12H0Z"/>
<path fill="#424998" d="M0 11l7 3 5 6 9 4 7 1 7-4 7 1v10H0Z"/>
<path fill="url(#sea)" d="M0 26H42V43H0Z"/>
<path d="M14 26l8 1-7 1 15 1-12 1 4 1-17 .5L18 30 9 29l9-1Z" fill="#FFF9EF" opacity=".76"/>
<path d="M0 20l10 3 4 5-6 2 5 1 10 2-9 4 3 5H0Z" fill="#132F68"/>
</g>
<rect x="1.5" y="1.5" width="39" height="39" rx="9.5" fill="none" stroke="#FFF" stroke-opacity=".25"/>
<circle cx="36" cy="36" r="9.5" fill="#2466EE" stroke="SURFACE" stroke-width="2.2"/>
<path stroke="white" fill="none" stroke-linecap="round" stroke-linejoin="round" stroke-width="2" d="M32 36l2.7 2.7 5.3-5.3"/>
</svg>)svg",
    R"svg(<svg width="46" height="46" viewBox="0 0 46 46" xmlns="http://www.w3.org/2000/svg">
<defs><linearGradient id="b" x1=".24" y1="0" x2=".55" y2="1"><stop stop-color="#70C7FF"/><stop offset=".42" stop-color="#388DFB"/><stop offset="1" stop-color="#164BE8"/></linearGradient>
<linearGradient id="c" x2=".25" y2="1"><stop stop-color="#FFF"/><stop offset="1" stop-color="#C5EBFF"/></linearGradient></defs>
<rect x="1" y="1" width="40" height="40" rx="10" fill="url(#b)"/>
<rect x="1.5" y="1.5" width="39" height="39" rx="9.5" fill="none" stroke="#FFF" stroke-opacity=".25"/>
<path fill="#0640C6" opacity=".26" d="M14 31a7.1 7.1 0 0 1-1.4-14A9.4 9.4 0 0 1 30.8 19 6 6 0 0 1 30 31Z"/>
<path fill="url(#c)" d="M14 29.5a7.1 7.1 0 0 1-1.4-14A9.4 9.4 0 0 1 30.8 17.5 6 6 0 0 1 30 29.5Z"/>
<path d="M17 22l4-4 4 4m-4-3.5V26" fill="none" stroke="#246CF2" stroke-width="2.2" stroke-linejoin="round" stroke-linecap="round"/>
</svg>)svg",
    R"svg(<svg width="46" height="46" viewBox="0 0 46 46" xmlns="http://www.w3.org/2000/svg">
<defs><linearGradient id="g" x1=".35" y1="0" x2=".65" y2="1"><stop stop-color="#B99EFF"/><stop offset=".52" stop-color="#7955F2"/><stop offset="1" stop-color="#4927BF"/></linearGradient></defs>
<rect x="1" y="1" width="40" height="40" rx="10" fill="url(#g)"/>
<rect x="1.5" y="1.5" width="39" height="39" rx="9.5" fill="none" stroke="#FFF" stroke-opacity=".3"/>
<path d="M8.5 24q-1 1 0 1.9l11 6.1q1.5.9 3 0l11-6.1q1-.9 0-1.9L21 17Z" fill="#C7BDFF"/>
<path d="M8.5 19q-1 1 0 1.9l11 6.1q1.5.9 3 0l11-6.1q1-.9 0-1.9L21 12Z" fill="#EEE6FF" stroke="#8A67E5" stroke-width=".7"/>
<path d="M8.5 14q-1 1 0 1.9l11 6.1q1.5.9 3 0l11-6.1q1-.9 0-1.9l-11-5.7q-1.5-.8-3 0Z" fill="white" stroke="#AC89FA" stroke-width=".75"/>
</svg>)svg"};

}

#endif  // XOS_UI_VIEW_X_TOAST_ART_H

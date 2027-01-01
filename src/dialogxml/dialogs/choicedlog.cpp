/*
 *  dlogutil.cpp
 *  BoE
 *
 *  Created by Celtic Minstrel on 11/05/09.
 *
 */

#include "choicedlog.hpp"

#include <functional>
#include "dialogxml/modern/modern.hpp"
#include "dialogxml/widgets/control.hpp"
#include "fileio/resmgr/res_dialog.hpp"

cChoiceDlog::cChoiceDlog(std::string file, std::vector<std::string> buttons, cDialog* p) : dlg(*ResMgr::dialogs.get(file), p) {
	using namespace std::placeholders;
	std::vector<std::string>::iterator iter = buttons.begin();
	while(iter != buttons.end()){
		dlg[*iter].attachClickHandler(std::bind(&cChoiceDlog::onClick,this,_1,_2));
		iter++;
	}
}

cChoiceDlog::cChoiceDlog(cDialog* p) : dlg(p) {}

cChoiceDlog::cChoiceDlog(std::string file, cDialog* p)
	: cChoiceDlog(file, {"okay"}, p) {}

// so that the caller can set up aspects of the dialog if necessary
cDialog* cChoiceDlog::operator->(){
	return &dlg;
}

std::string cChoiceDlog::show(){
	if(composited_dialogs()) {
		// The modern interface: the XML content is fed into the new engine.
		// The dialog was constructed from its XML file and customised by the
		// caller through operator->(); its live controls carry the content.
		moddlg::cSpec spec = moddlg::spec_from_dialog(dlg, dlg.getDefnId());
		if(spec.buttons.empty()) {
			moddlg::cBtn okay;
			okay.id = "okay";
			okay.label = "OK";
			okay.role = moddlg::BTN_OK;
			spec.buttons.push_back(okay);
			spec.default_btn = "okay";
			spec.escape_btn = "okay";
		}
		return moddlg::show(spec);
	}
	dlg.run();
	return dlg.getResult<std::string>();
}

bool cChoiceDlog::onClick(cDialog& me, std::string id){
	me.setResult(id);
	me.toast(true);
	return true;
}

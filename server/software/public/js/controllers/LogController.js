app.controller('logCtrl', function($scope, $http, authenticationService, ajaxChecker){
	$scope.filterExpanded=false;
	$scope.pageNumber=1;
	$scope.pageNumberBox=1;

	$scope.loadLog = function(){
		$scope.log = null;
		const filters = [];
		if($scope.firstNameFilter)
			filters.push("firstName+eq+" + $scope.firstNameFilter);
		if($scope.lastNameFilter)
			filters.push("lastName+eq+" + $scope.lastNameFilter);
		if($scope.logTypeFilter)
			filters.push("logType+eq+" + $scope.logTypeFilter);
		if($scope.messageFilter)
			filters.push("message+eq+" + $scope.messageFilter);
		let params = '$filter=' + filters.join("+and+");
		params += "&$page=" + $scope.pageNumberBox;
		console.log("log filter params: " + params);
		$http.get('/api/log?'+params).success(function(response){
			if(ajaxChecker.checkAjax(response)){
				$scope.log = response;
			}
		});
	};

	$scope.toggleFilters = function(){
		$scope.filterExpanded = !$scope.filterExpanded;
	}

	$scope.setPage = function(num){
		$scope.pageNumber = parseInt(num);
		$scope.pageNumberBox = parseInt(num);
		$scope.loadLog();
	}
	
	$scope.loadLog();
});
